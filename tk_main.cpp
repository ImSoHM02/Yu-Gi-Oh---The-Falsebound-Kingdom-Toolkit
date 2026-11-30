/*
 * fk_toolkit: the Falsebound Kingdom Toolkit for Yu-Gi-Oh! The Falsebound Kingdom (a separate program from the PC port).
 *
 *   fk_toolkit [--disc <iso>] [options]
 *
 * Started without options (a double click) it opens the GUI with a start screen (Open ISO..., recent images); with --disc the disc
 * is opened at once. The tabs: Model Viewer (every model archive and TPL texture of the disc drawn with the game's own HSD library
 * through Aurora; glTF 2.0 and PNG export), Import (glTF onto a donor monster) and Patch (patched images, PC-port mod folders and
 * .fkp patch files; fk_isotool is its command-line twin). Every option of the former fk_modelview works as before; MANUAL.md lists
 * them. The program reads the user's disc and never writes to it.
 *
 * This file: options, the command-line modes that need no window (--list, --text, --info, --arcdump, --roundtrip), starting
 * Aurora and HSD, --override and --import; then the GUI (tk_app.cpp, tabs in tk_tab_*.cpp).
 */
#include <imgui.h>

#include <aurora/aurora.h>
#include <aurora/main.h> /* `#define main aurora_main` */

#include <SDL3/SDL_video.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "mv_core.h"
#include "port_test_window.h" /* the game's --minimized / --offscreen for test runs */
#include "mv_gltfprop.h"
#include "mv_import.h"
#include "mv_arcwalk.h"
#include "mv_census.h"
#include "mv_hsdarc.h"
#include "mv_stage.h"
#include "tk_app.h"
#include "tk_options.h"
#include "tk_viewer.h"

extern "C" void port_attach_console(void); /* src/win_console.c (its header has no extern "C") */

namespace tk {

int find_entry(const MvCatalog* c, const std::string& sel)
{
    int group = 0;
    std::string num = sel;
    size_t colon = sel.find(':');

    if (colon != std::string::npos) {
        std::string g = sel.substr(0, colon);

        num = sel.substr(colon + 1);
        group = g == "monster" ? 0 : (g == "scene" ? 1 : std::atoi(g.c_str()));
    }
    int id = (int)std::strtol(num.c_str(), nullptr, 0);

    for (int i = 0; i < c->n; i++) {
        if (c->e[i].group == group && c->e[i].id == id) {
            return i;
        }
    }
    return -1;
}

std::vector<int> parse_ids(const std::string& list)
{
    std::vector<int> v;
    size_t p = 0;

    while (p < list.size()) {
        size_t q = list.find(',', p);

        if (q == std::string::npos) {
            q = list.size();
        }
        v.push_back((int)std::strtol(list.substr(p, q - p).c_str(), nullptr, 0));
        p = q + 1;
    }
    return v;
}

} // namespace tk

namespace {

using tk::find_entry;
using tk::parse_ids;

void log_cb(AuroraLogLevel level, const char* module, const char* message, unsigned int len)
{
    static const char* const names[] = { "DEBUG", "INFO", "WARNING", "ERROR", "FATAL" };
    (void)len;
    if (level >= LOG_WARNING) {
        std::fprintf(level >= LOG_ERROR ? stderr : stdout, "[%s: %s;%s]\n", names[level], module, message);
    }
    if (level == LOG_FATAL) {
        std::fflush(stdout);
        std::abort();
    }
}

void usage()
{
    std::printf("fk_toolkit [--disc <iso>] [--window-pos X,Y] [--window WxH] [--user-dir D] [--out D]\n"
                "  (no options: the GUI with a start screen; File > Open ISO...)\n"
                "  --minimized, --offscreen     start minimized without taking the focus, or beyond the desktop's right edge\n"
                "                               (window screenshots need --offscreen); PORT_WINDOW_MINIMIZED=1|offscreen\n"
                "  --list                       print the catalogue\n"
                "  --text <id>                  print a message of the text bank\n"
                "  --info <sel,sel,..>          print what model archives hold (no window); sel = monster id, or group:id (1 scenes, 2 arena pieces id = arena*100+piece, 3 stage pieces)\n"
                "  --select <monster:ID>        open an entry at start (ID may be 0x..)\n"
                "  --export-dir <dir>           the export folder of the Model Viewer for this run (otherwise the last one used, kept in the user dir)\n"
                "  --test-ui <a,..>             test hook: run actions without clicks, then exit (DEVELOPING.md \"Test hooks\"); --test-ui-file <f>: one per line\n"
                "  --export-all <dir>           export every monster to glTF (+ PNG textures), then exit\n"
                "  --export-ids <a,b,..>        with --export-all: only these ids\n"
                "  --export-groups <g,g,..>     with --export-all: catalogue groups to export (0 monsters, 1 event scenes, 2 arena scenery, 3 stage scenery; default 0)\n"
                "  --export-textures <dir>      export every TPL texture file and the textures of every model as PNG, then exit\n"
                "  --no-anim, --fps N           glTF export without animations / baked at N samples per second\n"
                "  --screenshot <png> --select S   draw the entry once and save the window as PNG, then exit\n"
                "  --screenshot-dir <dir> --shot-ids a,b,..   one PNG per monster id\n"
                "  --shot-yaw/--shot-pitch/--shot-set/--shot-frame, --shot-ui   camera, pose and panel for screenshots\n"
                "  --roundtrip <ids|all>        archive writer test: write each model archive back (original layout: byte compare; every block\n"
                "                               moved: relocations and the decoded model compared), no window; --roundtrip-groups g,g (default 0)\n"
                "  --import <file.gltf|.glb> --donor <monster id> --import-out <file.dat>\n"
                "                               import a model onto the donor's skeleton and animations (IMPORT.md); with\n"
                "                               --screenshot the result is drawn; --tex-format cmpr|rgb5a3|rgba8, --keep-matanim\n"
                "  --gltf-prop <file.gltf|.glb> --prop-out <file.dat> [--prop-scale N] [--tex-format auto|cmpr|rgb5a3|rgba8]\n"
                "               [--max-texture N] [--no-mipmaps]   convert a glTF into a static prop's model archive and print the\n"
                "                               conversion report (no window, no disc; --out works for --prop-out)\n"
                "  --override <id>=<file.dat>   show this archive for monster <id> instead of the disc's (repeatable)\n"
                "  --scene <file.fkscene>       open a scene in the Scene tab; with --scene-capture <png> capture it and exit\n"
                "                               (--capture-size WxH, --capture-transparent or --capture-opaque override the file's settings)\n"
                "  --scene-anim <file.fkscene> --anim-out <path> [--anim-format apng|gif|png] [--anim-frames A-B] [--anim-set N]\n"
                "               [--anim-fps 30|60] [--turntable <deg> [--turntable-frames N]]   an animated capture of a scene, then exit\n"
                "  --scene-frame-all            with --scene: frame every visible model before the capture (camera direction and field of view kept)\n"
                "  --scene-joints <model> [--set N] [--frame F] [--keep-held] [--out <file>]\n"
                "                               one line per joint of a model at a pose: index, parent, flags, world position and what it\n"
                "                               does (game IK joint, IK target and the joint it follows, held item, mesh); --set -1 = rest pose\n"
                "  --anim-census <txt> [--census-pngs <dir>] [--census-all]   material, texture-swap and shape animations of every\n"
                "                               monster (--census-all: every model archive), the swap images as PNG\n"
                "  --arcdump <sel>              print the joints, DObjs, PObjs and vertex formats of an archive\n"
                "  --dump-joints <sel,..|all> --dump-out <dir> [--dump-step N]   test option: every joint's matrix as drawn, at the rest\n"
                "                               pose and every Nth frame of every animation set, one binary file per model (MANUAL.md)\n"
                "  --no-verify                  accept a disc that is not the USA GYFEA4\n"
                "  --no-reopen                  do not reopen the last ISO at start\n"
                "  --area <id>                  start in an area: monsters, maps, story, explore or all\n");
}

/* --gltf-prop: a static prop from a glTF, with the conversion report on stdout. 0 written, 1 refused. */
int run_gltf_prop(const tk::Options& o)
{
    std::string out = !o.prop_out.empty() ? o.prop_out : o.out_dir;
    MvPropOptions po;
    MvPropReport rep;
    char err[400] = "", sum[600];
    size_t n = 0;

    if (out.empty()) {
        std::fprintf(stderr, "fk_toolkit: --gltf-prop needs --prop-out <file.dat>\n");
        return 2;
    }
    mv_prop_options_default(&po);
    if (o.prop_scale > 0) {
        po.scale = o.prop_scale;
    }
    po.tex_format = o.tex_format;
    if (o.max_texture > 0) {
        po.max_tex = o.max_texture;
    }
    po.no_mipmaps = o.no_mipmaps ? 1 : 0;
    uint8_t* b = mv_gltf_prop(o.gltf_prop.c_str(), &po, &n, &rep, err, sizeof(err));
    std::fputs(rep.lines, stdout);
    if (b == nullptr) {
        std::printf("refused: %s\n", err);
        return 1;
    }
    mv_prop_summary(&rep, sum, sizeof(sum));
    std::printf("%s\n", sum);
    FILE* f = std::fopen(out.c_str(), "wb");
    bool ok = f != nullptr && std::fwrite(b, 1, n, f) == n;
    if (f != nullptr) {
        ok = std::fclose(f) == 0 && ok;
    }
    std::free(b);
    if (!ok) {
        std::printf("refused: cannot write %s\n", out.c_str());
        return 1;
    }
    std::printf("wrote %s (%zu bytes, %d warning%s)\n", out.c_str(), n, rep.warnings, rep.warnings == 1 ? "" : "s");
    return 0;
}

/* The command-line modes without a window. Returns -1 when none was asked for. */
int run_no_window(const tk::Options& o)
{
    if (o.dump_text.empty() && !o.list && o.arcdump.empty() && o.roundtrip.empty() && o.info_ids.empty() && o.anim_census.empty()) {
        return -1;
    }
    char err[300] = "";

    if (o.disc.empty()) {
        std::fprintf(stderr, "fk_toolkit: pass --disc <GYFEA4 image> (or set YUGIOH_DISC). --help lists the options.\n");
        return 2;
    }
    MvDisc* disc = mv_disc_open(o.disc.c_str(), o.verify ? 1 : 0, err, sizeof(err));
    if (disc == nullptr) {
        std::fprintf(stderr, "fk_toolkit: %s\n", err);
        return 1;
    }
    if (err[0] != '\0') {
        std::fprintf(stderr, "fk_toolkit: %s\n", err);
    }
    MvCatalog* cat = mv_catalog_build(disc);
    if (cat == nullptr || cat->n == 0) {
        std::fprintf(stderr, "fk_toolkit: the disc has none of the expected archives\n");
        return 1;
    }
    int rc = 0;

    if (!o.dump_text.empty()) {
        for (int id : parse_ids(o.dump_text)) {
            char t[512];

            mv_text_message(disc, id, t, sizeof(t));
            std::printf("%d: %s\n", id, t);
        }
    } else if (o.list) {
        for (int i = 0; i < cat->n; i++) {
            std::printf("%4d  [%s]  %s  (%s +0x%X, %u bytes)\n", i, cat->group_name[cat->e[i].group], cat->e[i].label, cat->e[i].path,
                        (unsigned)cat->e[i].offset, (unsigned)cat->e[i].size);
        }
    } else if (!o.arcdump.empty()) { /* joints, DObjs, PObjs and vertex formats of an archive as the importer sees them */
        int e = find_entry(cat, o.arcdump);
        char err2[200] = "";
        MvModel* m = e >= 0 ? mv_model_load(disc, &cat->e[e], err2, sizeof(err2)) : nullptr;

        if (m == nullptr) {
            std::printf("%s: cannot load %s\n", o.arcdump.c_str(), err2);
            rc = 1;
        } else {
            size_t rn = 0;
            const uint8_t* raw = mv_model_raw(m, &rn);
            HaArc* arc = ha_parse(raw, rn, err2, sizeof(err2));
            AwModel wm;

            if (arc == nullptr || !aw_walk(arc, &wm, err2, sizeof(err2))) {
                std::printf("cannot walk: %s\n", err2);
                rc = 1;
            } else {
                aw_dump(&wm, stdout);
                aw_free(&wm);
            }
            if (arc != nullptr) {
                ha_free(arc);
            }
            mv_model_free(m);
        }
    } else if (!o.anim_census.empty()) { /* material, texture and shape animations of every monster (MANUAL.md "Expressions") */
        FILE* f = std::fopen(o.anim_census.c_str(), "w");
        MvCensusCounts all{};
        int with_swap = 0, with_shape = 0, with_mat = 0, with_ik = 0, n = 0;

        if (f == nullptr) {
            std::fprintf(stderr, "fk_toolkit: cannot write %s\n", o.anim_census.c_str());
            rc = 1;
        } else {
            if (!o.census_pngs.empty()) {
                mv_mkdir(o.census_pngs.c_str());
            }
            for (int i = 0; i < cat->n; i++) {
                const MvEntry& en = cat->e[i];
                char err2[200] = "", base[64];

                if (en.kind != MV_KIND_MODEL || (en.group != 0 && !o.census_all)) {
                    continue;
                }
                MvModel* m = mv_model_load(disc, &en, err2, sizeof(err2));

                if (m == nullptr) {
                    std::fprintf(f, "%s: cannot load: %s\n", en.label, err2);
                    continue;
                }
                tk::entry_base(en, base, sizeof(base));
                std::fprintf(f, "%s\n", en.label);
                MvCensusCounts c{};
                mv_anim_census(m, f, o.census_pngs.empty() ? nullptr : o.census_pngs.c_str(), base, &c);
                std::fprintf(f, "  = material colour %d, texture swaps %d, texture scrolls %d, other texture tracks %d, render %d, shape %d\n", c.mat_color,
                             c.tex_swap, c.tex_scroll, c.tex_other, c.render_anim, c.shape);
                all.mat_color += c.mat_color;
                all.tex_swap += c.tex_swap;
                all.tex_scroll += c.tex_scroll;
                all.tex_other += c.tex_other;
                all.render_anim += c.render_anim;
                all.shape += c.shape;
                all.pngs += c.pngs;
                with_swap += c.tex_swap != 0;
                with_shape += c.shape != 0;
                with_mat += (c.mat_color + c.tex_swap + c.tex_scroll + c.tex_other + c.render_anim) != 0;
                with_ik += c.ik_joints != 0;
                all.ik_joints += c.ik_joints;
                n++;
                mv_model_free(m);
            }
            std::fprintf(f,
                         "TOTAL %d archives: %d with material/texture animation, %d with texture swaps, %d with shape animation; tracks: colour %d, swap %d, "
                         "scroll %d, other %d, render %d, shape %d; %d swap images written; %d with the game's own IK (%d IK joints)\n",
                         n, with_mat, with_swap, with_shape, all.mat_color, all.tex_swap, all.tex_scroll, all.tex_other, all.render_anim, all.shape, all.pngs, with_ik, all.ik_joints);
            std::fclose(f);
            std::printf("census of %d archives written to %s (%d with texture swaps, %d with shape animation)\n", n, o.anim_census.c_str(), with_swap,
                        with_shape);
        }
    } else if (!o.roundtrip.empty()) { /* the archive writer's round trip (IMPORT.md) */
        std::vector<int> ids = o.roundtrip == "all" ? std::vector<int>() : parse_ids(o.roundtrip);
        std::vector<int> groups = o.roundtrip_groups.empty() ? std::vector<int>{ 0 } : parse_ids(o.roundtrip_groups);
        int n = 0, ident = 0, moved = 0, equiv = 0, fail = 0;

        for (int i = 0; i < cat->n; i++) {
            const MvEntry& en = cat->e[i];
            MvRoundtrip r;

            if (en.kind != MV_KIND_MODEL || std::find(groups.begin(), groups.end(), en.group) == groups.end() ||
                (!ids.empty() && std::find(ids.begin(), ids.end(), en.id) == ids.end())) {
                continue;
            }
            n++;
            if (!mv_roundtrip_entry(disc, &en, &r)) {
                std::printf("%-40s FAILED: %s\n", en.label, r.msg);
                fail++;
                continue;
            }
            ident += r.identical;
            moved += r.moved_relocs_ok;
            equiv += r.moved_equivalent;
            std::printf("%-40s %7u bytes %5d blocks %5d pointers  original layout: %s%s  moved: relocations %s, model %s%s%s\n", en.label,
                        (unsigned)r.file_size, r.blocks, r.pointers, r.identical ? "identical" : "DIFFERS", r.tail_zero ? "" : " (record tail not zero)",
                        r.moved_relocs_ok ? "ok" : "BAD", r.moved_equivalent ? "same" : "DIFFERS", r.msg[0] ? ": " : "", r.msg);
            if (!r.identical) {
                std::printf("    first difference at 0x%X (written %u bytes)\n", (unsigned)r.first_diff, (unsigned)r.written_size);
            }
        }
        std::printf("round trip: %d archives, %d byte-identical, %d moved with correct relocations, %d decode the same, %d failed\n", n, ident, moved, equiv,
                    fail);
        rc = (ident == n && equiv == n) ? 0 : 1;
    } else { /* --info: what a model archive holds (the rest pose is the file's, without the game's IK solve) */
        std::vector<std::string> sels;
        for (size_t p = 0; p < o.info_ids.size();) {
            size_t q = o.info_ids.find(',', p);

            if (q == std::string::npos) {
                q = o.info_ids.size();
            }
            sels.push_back(o.info_ids.substr(p, q - p));
            p = q + 1;
        }
        for (const std::string& sel : sels) {
            int e = find_entry(cat, sel);
            char err2[200] = "";

            if (e < 0) {
                std::printf("%s: no such entry\n", sel.c_str());
                continue;
            }
            MvModel* m = mv_model_load(disc, &cat->e[e], err2, sizeof(err2));

            if (m == nullptr) {
                std::printf("%s: cannot load: %s\n", cat->e[e].label, err2);
                continue;
            }
            const MvModelInfo* in = mv_model_info(m);
            int lens[MV_MAX_SETS];

            mv_model_anim_lengths(m, lens);
            std::printf("%s\n  archive %u bytes, %d model set(s), %d joints, %d DObjs, %d PObjs (%d envelope, %d shape-animated), %d MObjs, %d textures, camera %d, lights %d, fog %d\n  animation sets (frames):",
                        cat->e[e].label, in->raw_size, in->n_sets, in->joints, in->dobjs, in->pobjs, in->envelope_pobjs, in->shape_pobjs, in->mobjs, in->textures,
                        in->has_camera, in->n_lights, in->has_fog);
            for (int i = 0; i < MV_MAX_SETS; i++) {
                if (lens[i] > 0) {
                    std::printf(" %d:%d", i, lens[i]);
                }
            }
            std::printf("\n  rest-pose bounds: %.1f %.1f %.1f .. %.1f %.1f %.1f\n", in->bmin[0], in->bmin[1], in->bmin[2], in->bmax[0], in->bmax[1], in->bmax[2]);
            mv_model_free(m);
        }
    }
    mv_catalog_free(cat);
    mv_disc_close(disc);
    return rc;
}

/* --import on the command line (needs HSD up: the donor's rest pose comes from the game's own joint tree). Returns -1 to go on to
 * the window (a screenshot or export of the result was asked for), else the exit code. */
/* --dump-joints: the joint matrices of models as drawn, for checking exports against the game's own matrices (DEVELOPING.md). */
int run_cli_dump_joints(const tk::Options& o, MvDisc* disc, MvCatalog* cat)
{
    std::vector<int> entries;
    int failed = 0;

    if (o.dump_joints == "all") {
        for (int i = 0; i < cat->n; i++) {
            if (cat->e[i].group == 0) {
                entries.push_back(i);
            }
        }
    } else {
        size_t p = 0;

        while (p < o.dump_joints.size()) {
            size_t q = o.dump_joints.find(',', p);
            std::string sel = o.dump_joints.substr(p, q == std::string::npos ? std::string::npos : q - p);
            int e = find_entry(cat, sel);

            if (e < 0) {
                std::fprintf(stderr, "fk_toolkit: --dump-joints: no entry %s\n", sel.c_str());
                return 1;
            }
            entries.push_back(e);
            p = q == std::string::npos ? o.dump_joints.size() : q + 1;
        }
    }
    mv_mkdir(o.dump_out.empty() ? "." : o.dump_out.c_str());
    for (int e : entries) {
        char err2[400] = "", base[64], path[700];
        MvModel* m = mv_model_load(disc, &cat->e[e], err2, sizeof(err2));
        int rec;

        if (m == nullptr) {
            std::printf("FAIL %s: %s\n", cat->e[e].label, err2);
            failed++;
            continue;
        }
        tk::entry_base(cat->e[e], base, sizeof(base));
        std::snprintf(path, sizeof(path), "%s/joints_%s.bin", o.dump_out.empty() ? "." : o.dump_out.c_str(), base);
        rec = mv_model_dump_joints(m, path, o.dump_step);
        if (rec < 0) {
            std::printf("FAIL %s: cannot write %s\n", cat->e[e].label, path);
            failed++;
        } else {
            std::printf("OK   %s: %d records -> %s\n", cat->e[e].label, rec, path);
        }
        mv_model_free(m);
    }
    std::printf("dump: %d ok, %d failed\n", (int)entries.size() - failed, failed);
    return failed ? 1 : 0;
}

/* --scene-joints: one line per joint of a model at a pose, as the Scene tab poses it (MANUAL.md "Command line"). */
int run_cli_scene_joints(const tk::Options& o, MvDisc* disc, MvCatalog* cat)
{
    std::string sel = o.scene_joints;
    int e = find_entry(cat, sel.find(':') == std::string::npos ? "monster:" + sel : sel);
    char err2[400] = "";

    if (e < 0) {
        std::fprintf(stderr, "fk_toolkit: --scene-joints: no model %s\n", sel.c_str());
        return 1;
    }
    MvModel* m = mv_model_load(disc, &cat->e[e], err2, sizeof(err2));
    if (m == nullptr || !mv_model_build(m)) {
        std::fprintf(stderr, "fk_toolkit: --scene-joints: %s: %s\n", cat->e[e].label, m == nullptr ? err2 : "no joint tree");
        mv_model_free(m);
        return 1;
    }
    int lens[MV_MAX_SETS];
    mv_model_anim_lengths(m, lens);
    int set = o.joints_set;
    if (set == -2) {
        set = -1;
        for (int i = 0; i < MV_MAX_SETS; i++) {
            if (lens[i] > 0) {
                set = i;
                break;
            }
        }
    }
    if (set >= MV_MAX_SETS || (set >= 0 && lens[set] <= 0)) {
        std::fprintf(stderr, "fk_toolkit: --scene-joints: %s has no animation set %d\n", cat->e[e].label, set);
        mv_model_free(m);
        return 1;
    }
    int n = mv_model_joint_count(m);
    mv_model_set_keep_held(m, o.joints_keep_held ? 1 : 0);
    mv_model_apply_pose(m, set, o.joints_frame, nullptr);
    std::vector<float> w((size_t)std::max(n, 1) * 16);
    mv_model_joint_worlds(m, w.data());

    std::string out;
    char line[400];
    std::snprintf(line, sizeof(line), "# %s, %s frame %g%s: %d joints\n", cat->e[e].label, set < 0 ? "rest pose" : ("set " + std::to_string(set)).c_str(),
                  set < 0 ? 0.0 : (double)o.joints_frame, o.joints_keep_held ? ", held items kept in hand" : "", n);
    out += line;
    out += "# notes: game-IK = the game's IK solve sets the joint's turn; IK-target(follows N) = the chain aims at it and it sits on joint N;\n"
           "#        constrained(on N) = its position is put on joint N; held-item = an animation set switches that on and off;\n"
           "#        mesh = mesh parts hang on it; copy = a part of an instance copy (shares its joint);\n"
           "#        goal-of(IK target N) = moving this joint steers that IK chain; followed-by(N) = joint N is put on this one\n";
    out += "# joint parent flags    x          y          z          notes\n";
    /* who follows whom: IK targets on their goal joints, constrained joints on theirs */
    std::vector<std::string> followed((size_t)std::max(n, 1));
    for (int i = 0; i < n; i++) {
        int g = mv_model_joint_game_ik(m, i) == 2 ? mv_model_joint_ik_goal(m, i) : -1;
        int c = mv_model_joint_held_goal(m, i);
        if (g >= 0) {
            followed[(size_t)g] += " goal-of(IK target " + std::to_string(i) + ")";
        }
        if (c >= 0) {
            followed[(size_t)c] += " followed-by(" + std::to_string(i) + ")";
        }
    }
    for (int i = 0; i < n; i++) {
        uint32_t f = mv_model_joint_flags(m, i);
        int ik = mv_model_joint_game_ik(m, i);
        int goal = ik == 2 ? mv_model_joint_ik_goal(m, i) : -1;
        int held = mv_model_joint_held_goal(m, i);
        std::string notes = followed[(size_t)i];

        if (ik == 1) {
            notes += " game-IK";
        } else if (ik == 2) {
            notes += " IK-target";
            if (goal >= 0) {
                notes += "(follows " + std::to_string(goal) + ")";
            }
        }
        if (held >= 0) {
            notes += " constrained(on " + std::to_string(held) + ")";
            if (mv_model_joint_is_held(m, i)) {
                notes += " held-item";
            }
        }
        if (mv_model_joint_has_mesh(m, i)) {
            notes += " mesh";
        }
        if (!mv_model_joint_editable(m, i)) {
            notes += " copy";
        }
        const float* p = &w[(size_t)i * 16 + 12];
        std::snprintf(line, sizeof(line), "%5d %6d %08X %10.4f %10.4f %10.4f%s\n", i, mv_model_joint_parent(m, i), (unsigned)f, p[0], p[1], p[2],
                      notes.c_str());
        out += line;
    }
    mv_model_free(m);
    if (o.out_dir.empty()) {
        std::fwrite(out.data(), 1, out.size(), stdout);
        return 0;
    }
    FILE* fo = std::fopen(o.out_dir.c_str(), "wb");
    if (fo == nullptr) {
        std::fprintf(stderr, "fk_toolkit: --scene-joints: cannot write %s\n", o.out_dir.c_str());
        return 1;
    }
    std::fwrite(out.data(), 1, out.size(), fo);
    std::fclose(fo);
    std::printf("wrote %s (%d joints)\n", o.out_dir.c_str(), n);
    return 0;
}

int run_cli_import(tk::Options& o, MvDisc* disc, MvCatalog* cat)
{
    int e = find_entry(cat, "monster:" + (o.import_donor.empty() ? std::string("0") : o.import_donor));
    char err2[400] = "";
    MvModel* donor = e >= 0 ? mv_model_load(disc, &cat->e[e], err2, sizeof(err2)) : nullptr;
    MvImportOptions io{};
    MvImportReport rep{};
    size_t n = 0;

    if (donor == nullptr) {
        std::fprintf(stderr, "fk_toolkit: donor %s: %s\n", o.import_donor.c_str(), e < 0 ? "no such monster" : err2);
        return 1;
    }
    io.tex_format = o.tex_format;
    io.keep_matanim = o.keep_matanim ? 1 : 0;
    io.pos_s16 = -1;
    io.size_cap = 0x80000;
    uint8_t* arc = mv_import_gltf(donor, o.import_gltf.c_str(), &io, &n, &rep, err2, sizeof(err2));
    std::printf("%s", rep.log);
    if (arc == nullptr) {
        std::fprintf(stderr, "fk_toolkit: import failed: %s\n", err2);
        mv_model_free(donor);
        return 1;
    }
    std::printf("import: %d meshes, %d primitives, %d vertices, %d triangles -> %d DObjs, %d PObjs, %d envelopes; materials %d reused, %d new; "
                "textures %d reused, %d new; %d blocks dropped; archive %u -> %u bytes (record 0x80000)\n",
                rep.meshes, rep.prims, rep.verts, rep.tris, rep.dobjs, rep.pobjs, rep.envelopes, rep.materials_reused, rep.materials_new,
                rep.textures_reused, rep.textures_new, rep.dropped_blocks, (unsigned)rep.old_size, (unsigned)rep.new_size);
    /* check: the converter must accept the result */
    {
        MvModel* chk = mv_model_load_bytes(&cat->e[e], arc, n, err2, sizeof(err2));

        if (chk == nullptr) {
            std::fprintf(stderr, "fk_toolkit: the imported archive does not load: %s\n", err2);
            free(arc);
            mv_model_free(donor);
            return 1;
        }
        const MvModelInfo* in = mv_model_info(chk);
        std::printf("loads: %d joints, %d DObjs, %d PObjs (%d envelope), %d textures\n", in->joints, in->dobjs, in->pobjs, in->envelope_pobjs, in->textures);
        mv_model_free(chk);
    }
    if (!o.import_out.empty()) {
        FILE* f = std::fopen(o.import_out.c_str(), "wb");

        if (f == nullptr || std::fwrite(arc, 1, n, f) != n) {
            std::fprintf(stderr, "fk_toolkit: cannot write %s\n", o.import_out.c_str());
            if (f != nullptr) {
                std::fclose(f);
            }
            free(arc);
            mv_model_free(donor);
            return 1;
        }
        std::fclose(f);
        std::printf("wrote %s\n", o.import_out.c_str());
    }
    mv_model_set_override(cat->e[e].path, cat->e[e].offset, arc, n);
    free(arc);
    mv_model_free(donor);
    if (o.screenshot.empty() && o.shot_dir.empty() && o.export_all.empty()) {
        return 0;
    }
    if (o.select.empty()) {
        o.select = "monster:" + o.import_donor;
    }
    return -1;
}

} // namespace

int main(int argc, char* argv[])
{
    tk::Options& o = tk::options();

    port_attach_console();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (const char* d = std::getenv("YUGIOH_DISC")) {
        o.disc = d;
    }
    for (int i = 1; i < argc; i++) {
        std::string s = argv[i];
        auto next = [&](std::string& dst) {
            if (i + 1 < argc) {
                dst = argv[++i];
            }
        };

        if (s == "--disc") next(o.disc);
        else if (s == "--out" || s == "--export-dir") next(o.out_dir);
        else if (s == "--test-ui") next(o.test_ui);
        else if (s == "--test-ui-file") next(o.test_ui_file);
        else if (s == "--user-dir") next(o.user_dir);
        else if (s == "--screenshot") next(o.screenshot);
        else if (s == "--screenshot-dir") next(o.shot_dir);
        else if (s == "--shot-ids") next(o.shot_ids);
        else if (s == "--select") next(o.select);
        else if (s == "--export-all") next(o.export_all);
        else if (s == "--export-ids") next(o.export_ids);
        else if (s == "--export-groups") next(o.export_groups);
        else if (s == "--export-textures") next(o.export_textures_dir);
        else if (s == "--list") o.list = true;
        else if (s == "--no-verify") o.verify = false;
        else if (s == "--no-reopen") o.no_reopen = true;
        else if (s == "--area") next(o.area);
        else if (s == "--no-anim") o.anim = false;
        else if (s == "--shot-ui") o.shot_ui = true;
        else if (s == "--shot-no-grid") o.shot_grid = false;
        else if (s == "--follow") o.follow = true;
        else if (s == "--fps" && i + 1 < argc) o.fps = std::max(1, std::atoi(argv[++i]));
        else if (s == "--shot-yaw" && i + 1 < argc) o.shot_yaw = (float)std::atof(argv[++i]);
        else if (s == "--shot-pitch" && i + 1 < argc) o.shot_pitch = (float)std::atof(argv[++i]);
        else if (s == "--shot-set" && i + 1 < argc) o.shot_set = std::atoi(argv[++i]);
        else if (s == "--shot-frame" && i + 1 < argc) o.shot_frame = (float)std::atof(argv[++i]);
        else if (s == "--text" && i + 1 < argc) o.dump_text = argv[++i];
        else if (s == "--info" && i + 1 < argc) o.info_ids = argv[++i];
        else if (s == "--roundtrip" && i + 1 < argc) o.roundtrip = argv[++i];
        else if (s == "--arcdump" && i + 1 < argc) o.arcdump = argv[++i];
        else if (s == "--scene" && i + 1 < argc) o.scene_file = argv[++i];
        else if (s == "--scene-capture" && i + 1 < argc) o.scene_capture = argv[++i];
        else if (s == "--capture-size" && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &o.capture_w, &o.capture_h);
        else if (s == "--capture-transparent") o.capture_transparent = 1;
        else if (s == "--capture-opaque") o.capture_transparent = 0;
        else if (s == "--scene-anim" && i + 1 < argc) o.scene_anim = argv[++i];
        else if (s == "--anim-out" && i + 1 < argc) o.anim_out = argv[++i];
        else if (s == "--anim-format" && i + 1 < argc) o.anim_format = argv[++i];
        else if (s == "--anim-frames" && i + 1 < argc) o.anim_frames = argv[++i];
        else if (s == "--anim-set" && i + 1 < argc) o.anim_set = std::atoi(argv[++i]);
        else if (s == "--anim-fps" && i + 1 < argc) o.anim_fps = std::atoi(argv[++i]);
        else if (s == "--turntable" && i + 1 < argc) { o.turntable_deg = (float)std::atof(argv[++i]); o.turntable_set = true; }
        else if (s == "--turntable-frames" && i + 1 < argc) o.turntable_frames = std::atoi(argv[++i]);
        else if (s == "--scene-frame-all") o.scene_frame_all = true;
        else if (s == "--scene-joints" && i + 1 < argc) o.scene_joints = argv[++i];
        else if (s == "--set" && i + 1 < argc) o.joints_set = std::atoi(argv[++i]);
        else if (s == "--frame" && i + 1 < argc) o.joints_frame = (float)std::atof(argv[++i]);
        else if (s == "--keep-held") o.joints_keep_held = true;
        else if (s == "--anim-census" && i + 1 < argc) o.anim_census = argv[++i];
        else if (s == "--census-pngs" && i + 1 < argc) o.census_pngs = argv[++i];
        else if (s == "--census-all") o.census_all = true;
        else if (s == "--dump-joints" && i + 1 < argc) o.dump_joints = argv[++i];
        else if (s == "--dump-out" && i + 1 < argc) o.dump_out = argv[++i];
        else if (s == "--dump-step" && i + 1 < argc) o.dump_step = std::max(1, std::atoi(argv[++i]));
        else if (s == "--import" && i + 1 < argc) o.import_gltf = argv[++i];
        else if (s == "--donor" && i + 1 < argc) o.import_donor = argv[++i];
        else if (s == "--import-out" && i + 1 < argc) o.import_out = argv[++i];
        else if (s == "--override" && i + 1 < argc) o.overrides.push_back(argv[++i]);
        else if (s == "--keep-matanim") o.keep_matanim = true;
        else if (s == "--gltf-prop" && i + 1 < argc) o.gltf_prop = argv[++i];
        else if (s == "--prop-out" && i + 1 < argc) o.prop_out = argv[++i];
        else if (s == "--prop-scale" && i + 1 < argc) o.prop_scale = (float)std::atof(argv[++i]);
        else if (s == "--max-texture" && i + 1 < argc) o.max_texture = std::atoi(argv[++i]);
        else if (s == "--no-mipmaps") o.no_mipmaps = true;
        else if (s == "--tex-format" && i + 1 < argc) {
            std::string f = argv[++i];
            o.tex_format = f == "cmpr" ? 14 : f == "rgb5a3" ? 5 : f == "rgba8" ? 6 : -1;
        }
        else if (s == "--roundtrip-groups" && i + 1 < argc) o.roundtrip_groups = argv[++i];
        else if (s == "--window-pos" && i + 1 < argc) std::sscanf(argv[++i], "%d,%d", &o.win_x, &o.win_y);
        else if (s == "--minimized") port_test_window_set_mode(PORT_TEST_WINDOW_MINIMIZED); /* test runs */
        else if (s == "--offscreen") port_test_window_set_mode(PORT_TEST_WINDOW_OFFSCREEN);
        else if (s == "--window" && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &o.win_w, &o.win_h);
        else if (s == "--help" || s == "-h") {
            usage();
            return 0;
        }
    }
    if (!o.gltf_prop.empty()) {
        return run_gltf_prop(o);
    }
    {
        int rc = run_no_window(o);
        if (rc >= 0) {
            return rc;
        }
    }
    const bool cli_window = !o.import_gltf.empty() || !o.export_all.empty() || !o.export_textures_dir.empty() || !o.screenshot.empty() ||
                            !o.shot_dir.empty() || !o.dump_joints.empty() || !o.scene_joints.empty();
    if (cli_window && o.disc.empty()) {
        std::fprintf(stderr, "fk_toolkit: pass --disc <GYFEA4 image> (or set YUGIOH_DISC). --help lists the options.\n");
        return 2;
    }
    /* the disc given on the command line is opened before the window: a wrong disc ends the run with the reason */
    std::shared_ptr<void> pre;
    if (!o.disc.empty()) {
        std::string error, warning;

        pre = tk::App::load_disc_now(o.disc, o.verify, error, warning);
        if (!pre) {
            std::fprintf(stderr, "fk_toolkit: %s\n", error.c_str());
            return 1;
        }
        if (!warning.empty()) {
            std::fprintf(stderr, "fk_toolkit: %s\n", warning.c_str());
        }
    }

    /* graphics */
    AuroraConfig config = {};
    config.appName = "fk_toolkit"; /* also the per-user folder (fk_toolkit.ini, imgui.ini) unless --user-dir */
    config.logCallback = log_cb;
    config.logLevel = LOG_INFO;
    config.mem1Size = MEM1_DEFAULT_SIZE;
    config.mem2Size = 0;
    config.windowWidth = (uint32_t)o.win_w;
    config.windowHeight = (uint32_t)o.win_h;
    config.windowPosX = port_test_window_create_x(o.win_x, o.win_y, 0); /* o.win_x, or beyond the desktop for --minimized / --offscreen */
    config.windowPosY = o.win_y;
    config.vsync = true;
    config.msaa = 4;
    if (!o.user_dir.empty()) {
        mv_mkdir(o.user_dir.c_str());
        config.userPath = o.user_dir.c_str();
        config.cachePath = o.user_dir.c_str(); /* the shader caches go with the settings */
    }
    /* PORT_CACHE_DIR, when set, moves the shader caches (dawn_cache.db, pipeline_cache.db) on its own, over --user-dir. */
    if (const char* cache = std::getenv("PORT_CACHE_DIR"); cache != nullptr && cache[0] != '\0') {
        mv_mkdir(cache);
        config.cachePath = cache; /* the environment block outlives the call; Aurora copies it */
        std::printf("fk_toolkit: cache folder (PORT_CACHE_DIR): %s\n", cache);
    }
    AuroraInfo init_info = aurora_initialize(argc, argv, &config);
    SDL_SetWindowTitle(aurora_get_window(), "Falsebound Kingdom Toolkit");
    port_test_window_apply(aurora_get_window());
    if (!mv_gfx_init()) {
        std::fprintf(stderr, "fk_toolkit: the HSD library did not start\n");
        aurora_shutdown();
        return 1;
    }
    if (pre) {
        MvCatalog* cat = tk::App::preloaded_cat(pre);

        for (const std::string& ov : o.overrides) { /* --override id=file.dat */
            size_t eq = ov.find('=');
            int e = eq == std::string::npos ? -1 : find_entry(cat, "monster:" + ov.substr(0, eq));
            std::ifstream in(eq == std::string::npos ? std::string() : ov.substr(eq + 1), std::ios::binary);
            std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

            if (e < 0 || bytes.empty()) {
                std::fprintf(stderr, "fk_toolkit: --override %s: no such monster or file\n", ov.c_str());
                aurora_shutdown();
                return 1;
            }
            mv_model_set_override(cat->e[e].path, cat->e[e].offset, bytes.data(), bytes.size());
        }
        if (!o.scene_joints.empty()) {
            int rc = run_cli_scene_joints(o, tk::App::preloaded_mv(pre), cat);

            pre.reset();
            aurora_shutdown();
            return rc;
        }
        if (!o.dump_joints.empty()) {
            int rc = run_cli_dump_joints(o, tk::App::preloaded_mv(pre), cat);

            pre.reset();
            aurora_shutdown();
            return rc;
        }
        if (!o.import_gltf.empty()) {
            int rc = run_cli_import(o, tk::App::preloaded_mv(pre), cat);

            if (rc >= 0) {
                pre.reset();
                aurora_shutdown();
                return rc;
            }
        }
    }
    int rc;
    {
        tk::App app;

        rc = app.run(init_info.userPath, pre);
    }
    pre.reset();
    aurora_shutdown();
    return rc;
}

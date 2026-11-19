/*
 * The Falsebound Kingdom Toolkit: command-line options (every option of the former fk_modelview keeps working; README.md lists
 * them). Parsed once in tk_main.cpp; tabs read them through tk::options().
 */
#ifndef TK_OPTIONS_H
#define TK_OPTIONS_H

#include <string>
#include <vector>

namespace tk {

struct Options {
    std::string disc, out_dir, user_dir, screenshot, shot_dir, select, shot_ids, export_all, export_textures_dir, dump_text;
    int win_x = -1, win_y = -1, win_w = 1280, win_h = 720;
    bool list = false, verify = true, anim = true, shot_ui = false, shot_grid = true, follow = false;
    int fps = 30;
    float shot_yaw = 0.55f, shot_pitch = 0.18f;
    int shot_set = -1;
    float shot_frame = 0;
    std::string export_ids, info_ids, export_groups;
    std::string test_ui;                      /* --test-ui a,b,c (README.md "Test hooks") */
    std::string test_ui_file;                 /* --test-ui-file <file>: one action per line */
    std::string roundtrip, roundtrip_groups;  /* archive writer round trip (mv_arctest.c) */
    std::string arcdump;                      /* --arcdump */
    std::string anim_census, census_pngs;     /* --anim-census <txt> [--census-pngs <dir>]: material/shape animation census */
    bool census_all = false;                  /* --census-all: every model archive, not only the monsters */
    std::string dump_joints, dump_out;        /* --dump-joints <sel,..|all> --dump-out <dir>: joint matrices as drawn (test option) */
    int dump_step = 1;                        /* --dump-step N: every Nth frame */
    std::string import_gltf, import_donor, import_out; /* --import (IMPORT.md) */
    std::vector<std::string> overrides;       /* --override id=file.dat */
    std::string gltf_prop, prop_out;          /* --gltf-prop <in> --prop-out <file>: a static prop from glTF (mv_gltfprop.h), no window */
    float prop_scale = 0;                     /* --prop-scale N: model units per metre (0 = the default) */
    int max_texture = 0;                      /* --max-texture N */
    bool no_mipmaps = false;                  /* --no-mipmaps */
    int tex_format = -1;
    bool keep_matanim = false;
    bool no_reopen = false;                   /* --no-reopen: do not reopen the last ISO at start */
    std::string area;                         /* --area <id>: the area for this run (tk_areas.h), no start-screen question */
    std::string scene_file;                   /* --scene <file.fkscene>: open it in the Scene tab at start */
    std::string scene_capture;                /* --scene-capture <png>: capture the scene, then exit */
    int capture_w = 0, capture_h = 0;         /* --capture-size WxH (0 = the scene file's) */
    int capture_transparent = -1;             /* --capture-transparent / --capture-opaque (-1 = the scene file's) */
    std::string scene_anim, anim_out, anim_format, anim_frames; /* --scene-anim <file> --anim-out <path> [--anim-format apng|gif|png] [--anim-frames A-B] */
    int anim_set = -1, anim_fps = 0, turntable_frames = 0;      /* --anim-set N, --anim-fps 30|60, --turntable-frames N */
    float turntable_deg = 0;                                    /* --turntable <degrees> */
    bool turntable_set = false;
    bool scene_frame_all = false;             /* --scene-frame-all: frame every visible model before the capture */
    std::string scene_joints, joints_out;     /* --scene-joints <model> [--set N] [--frame F] [--keep-held] [--out <file>] */
    int joints_set = -2;                      /* -2 = the first animation set the model has, -1 = the file's rest pose */
    float joints_frame = 0;
    bool joints_keep_held = false;
};

Options& options();

/* "monster:<id>" (0x.. or decimal), "<group index>:<id>" or a plain monster id -> catalogue index, or -1. */
int find_entry(const struct MvCatalog* c, const std::string& sel);
std::vector<int> parse_ids(const std::string& list);

} // namespace tk

#endif

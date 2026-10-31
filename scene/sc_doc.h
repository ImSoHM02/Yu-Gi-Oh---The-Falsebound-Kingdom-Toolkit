/*
 * The Scene tab's document: the models placed in a scene with their poses, the camera, the background, the lights and the capture
 * settings; scene files (.fkscene) and pose presets (.fkpose), both JSON. A file names models by their catalogue group and id and
 * holds no game data (no names, meshes or textures), so scenes can be shared: the reader needs its own disc.
 */
#ifndef SC_DOC_H
#define SC_DOC_H

#include <string>
#include <vector>

#include "mv_stage.h"
#include "sc_ik.h"

namespace tk {

struct SceneObject {
    int group = 0;                 /* catalogue group: 0 monsters, 1 event scenes, 2 arena pieces, 3 stage pieces */
    int id = 0;                    /* the entry's id in its group (monster id; arena * 100 + piece) */
    float pos[3] = { 0, 0, 0 };
    float rot[3] = { 0, 0, 0 };    /* degrees */
    float scale = 1.0f;
    bool visible = true;
    int set = 0;                   /* animation set, -1 = the file's rest pose */
    float frame = 0.0f;
    bool playing = false;
    float speed = 1.0f;
    bool keep_held = false;        /* the position constraints of ordinary joints off (a thrown staff stays in the hand) */
    std::vector<MvJointEdit> edits; /* one per joint (sized when the model is loaded) */
    std::vector<IkChain> ik;       /* IK chains (hands, feet) */
    int ik_sel = -1;

    /* runtime */
    MvModel* model = nullptr;
    std::string label;
    bool load_failed = false;
};

enum BgKind { BG_SOLID = 0, BG_GRADIENT = 1, BG_IMAGE = 2, BG_ARENA = 3, BG_STAGE = 4 };

struct SceneSettings {
    /* camera (orbit) */
    float yaw = 0.55f, pitch = 0.18f, dist = 300.0f;
    float target[3] = { 0, 0, 0 };
    float fov = 40.0f;
    /* background */
    int bg = BG_GRADIENT;
    float bg_top[3] = { 0.30f, 0.33f, 0.40f };
    float bg_bottom[3] = { 0.10f, 0.10f, 0.12f };
    std::string bg_image;          /* path of a PNG/JPG (kept as given) */
    int bg_fit = MV_FIT_COVER;
    int arena = 0, stage = 0;
    int time = 0;                  /* 0 day (the game's day: a scene opens on it), 1 evening, 2 night */
    bool env_lights = true;        /* the environment's own lights (else the viewer's) */
    bool env_fog = true;
    bool rare = false;             /* an arena's "one battle in ten" objects */
    bool animate_scenery = true;
    bool hide_place = false;       /* the arena or stage is not drawn, its lights and fog still light the models */
    /* the viewer's lights */
    bool lit = true;
    float ambient = 0.55f, diffuse = 0.75f, light_yaw = -0.6f, light_pitch = 0.7f;
    bool light_follows = true;
    /* a second light on the models (fill or rim), added to the viewer's or the place's lights */
    bool fill_on = false;
    float fill_color[3] = { 0.80f, 0.86f, 1.0f };
    float fill_strength = 0.6f;
    float fill_yaw = 2.6f, fill_pitch = 0.35f; /* radians; with fill_follows relative to the camera (yaw 0 = from the camera, pi = from behind) */
    bool fill_follows = true;
    /* camera */
    bool frame_all_on_open = false; /* frame every visible model whenever the scene is opened or captured from the command line */
    /* capture */
    int cap_w = 1920, cap_h = 1080;
    bool cap_window = true;        /* the view's own size */
    bool cap_transparent = false;
    /* animated capture */
    int anim_format = 0;           /* AnimFormat: 0 APNG, 1 GIF, 2 PNG frames */
    int anim_fps = 30;             /* 30 (the game's rate) or 60 (poses at half frames, the game's own keyframe interpolation) */
    bool anim_scene = true;        /* every model plays (from its own frame), or only the selected model */
    bool anim_play = true;         /* the selected model plays its set from anim_start to anim_end */
    float anim_start = 0, anim_end = -1; /* -1 = the set's last frame */
    bool anim_loop = true;         /* leave out the last frame (it equals the first in a loop) */
    float turn_deg = 0;            /* turntable: the camera orbits this far over the capture (0 = still camera) */
    int turn_frames = 60;          /* frames of a turntable without an animation */
    bool gif_transparent = true;
    float gif_bg[3] = { 1, 1, 1 };
};

struct ScenePose {
    int set = 0;
    float frame = 0.0f;
    std::vector<std::pair<int, MvJointEdit>> joints; /* only the edited ones */
};

/* Scene files. The writer stores every object (and the edited joints only); the reader returns objects without models. */
bool scene_save(const std::string& path, const SceneSettings& s, const std::vector<SceneObject>& objs, std::string& err);
bool scene_load(const std::string& path, SceneSettings& s, std::vector<SceneObject>& objs, std::string& err);

/* Pose presets: one file per pose. */
bool pose_save(const std::string& path, int group, int id, const ScenePose& p, std::string& err);
bool pose_load(const std::string& path, int& group, int& id, ScenePose& p, std::string& err);

} // namespace tk

#endif

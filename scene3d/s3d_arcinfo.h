/*
 * What a model archive offers as a prop, read from its big-endian bytes the way the game reads a prop's asset: the header (no external
 * symbols, a `scene_data`), its model sets, joints and meshes (DObjs), and for every mesh whether it can stand alone as a single-mesh
 * prop. Pure byte work, no HSD: any tab can ask (the 3D editor caches it per asset, Editor::arc_info).
 *
 * Meshes are numbered as the game numbers a prop's `part`: model set 0 first, from its root joint depth first, a joint's own DObjs in
 * their chain order before its children, no descent below an instance joint, the other model sets after it. A particle or spline joint
 * holds no DObjs. The 3D editor's runtime numbering (s3d_gfx.h) is the same; Editor::test_action("checkparts") compares the two.
 */
#ifndef S3D_ARCINFO_H
#define S3D_ARCINFO_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace tk::s3d {

struct ArcPart {
    bool ok = true;      /* can stand alone as a prop */
    std::string why;     /* when it cannot: "skinned to other joints", "under an IK joint", "on an instance joint" ... */
    int joint = 0;       /* the joint it hangs on, numbered in walk order (instance copies not counted) */
    int depth = 0;       /* joints from the model set's root to that joint */
    int pobjs = 0;       /* polygon objects of the mesh */
    uint32_t dl_bytes = 0; /* display-list bytes of its polygon objects (each draws n_display blocks of 32 bytes every frame) */
    int set = 0;         /* the model set */
};

struct ArcInfo {
    bool ok = false;     /* usable as a prop */
    std::string why;     /* when not */
    uint32_t size = 0;   /* the archive's own size (its header's first word) */
    uint32_t data = 0;   /* its data block */
    int model_sets = 0, joints = 0, dobjs = 0;
    uint32_t dl_bytes = 0; /* display-list bytes of every mesh: what one copy of the whole asset draws every frame */
    bool refs = false;   /* envelopes, constraints or instance joints (resolved per copy by the game) */
    std::vector<ArcPart> parts;
};

/* Reads the archive. False (and info.why) when the game would refuse it as a prop's asset. */
bool arc_info(const uint8_t* bytes, size_t size, ArcInfo& info);

} // namespace tk::s3d

#endif

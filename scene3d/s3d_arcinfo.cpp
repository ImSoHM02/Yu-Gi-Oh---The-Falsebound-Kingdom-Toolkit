/*
 * A prop's asset read from its archive bytes (s3d_arcinfo.h). The archive: a 0x20-byte header (file size, data size, relocations,
 * public and external symbol counts), the data block, the relocation table (data offsets of every pointer word) and the symbol table.
 * Only relocated words are pointers. HSD descriptor offsets used here (big-endian layout):
 *   SceneData   +0x00 the model set list (NULL-terminated pointers)
 *   ModelSet    +0x00 the root joint
 *   Joint       +0x04 flags, +0x08 child, +0x0C next, +0x10 DObj chain (no DObjs on a particle or spline joint), +0x3C inverse bind
 *               matrix (a skinning reference)
 *   DObj        +0x04 next, +0x0C PObj chain
 *   PObj        +0x04 next, +0x0C flags (type in bits 12-13: 0 rigid or one joint, 1 shape set, 2 envelope), +0x14 the joint a type-0
 *               PObj is bound to
 */
#include "s3d_arcinfo.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace tk::s3d {

namespace {

const uint32_t kNone = 0xFFFFFFFFu;
const int kMaxSets = 16, kMaxDepth = 96, kMaxNodes = 200000;
const uint32_t kPtcl = 1u << 5, kInstance = 1u << 12, kSpline = 1u << 14, kIk = 3u << 21;
const uint32_t kPobjTypeMask = 0x3000u, kEnvelope = 0x2000u;

uint32_t be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

struct Arc {
    const uint8_t* data = nullptr;
    uint32_t data_size = 0;
    std::vector<uint32_t> rel; /* sorted */
    uint32_t rd(uint32_t off) const { return data_size >= 4 && off <= data_size - 4 ? be32(data + off) : 0; }
    uint32_t ptr(uint32_t off) const
    {
        if (off == kNone || !std::binary_search(rel.begin(), rel.end(), off)) {
            return kNone;
        }
        uint32_t v = rd(off);
        return v < data_size ? v : kNone;
    }
};

struct Walk {
    const Arc* a = nullptr;
    ArcInfo* info = nullptr;
    int set = 0, depth = 0, nodes = 0;
    uint32_t flags[kMaxDepth] = {};
};

void walk_joint(Walk& w, uint32_t j)
{
    const Arc& a = *w.a;
    if (j == kNone || w.depth >= kMaxDepth || ++w.nodes > kMaxNodes || a.data_size < 0x40 || j > a.data_size - 0x40) {
        return;
    }
    uint32_t fl = a.rd(j + 4);
    w.flags[w.depth++] = fl;
    int joint = w.info->joints++;
    if (a.ptr(j + 0x3C) != kNone || (fl & kInstance)) {
        w.info->refs = true;
    }
    if (!(fl & (kPtcl | kSpline))) {
        for (uint32_t d = a.ptr(j + 0x10); d != kNone && ++w.nodes < kMaxNodes; d = a.ptr(d + 4)) {
            ArcPart p;
            p.joint = joint;
            p.depth = w.depth;
            p.set = w.set;
            for (uint32_t po = a.ptr(d + 12); po != kNone && ++w.nodes < kMaxNodes; po = a.ptr(po + 4)) {
                uint32_t type = a.rd(po + 12) >> 16 & kPobjTypeMask;
                p.pobjs++;
                p.dl_bytes += (a.rd(po + 12) & 0xFFFFu) * 32u;
                if (type == kEnvelope) {
                    w.info->refs = true;
                }
                if (p.ok && (type == kEnvelope || (type == 0 && a.ptr(po + 0x14) != kNone))) {
                    p.ok = false;
                    p.why = "skinned to other joints (an envelope mesh); only a rigid mesh can stand alone";
                }
            }
            for (int i = 0; i < w.depth; i++) {
                if (w.flags[i] & kIk) {
                    p.ok = false;
                    p.why = "hangs under an IK joint, whose matrix only the solver gives";
                }
            }
            if (fl & kInstance) {
                p.ok = false;
                p.why = "sits on an instance joint";
            }
            w.info->dl_bytes += p.dl_bytes;
            w.info->parts.push_back(p);
        }
    }
    if (!(fl & kInstance)) {
        for (uint32_t c = a.ptr(j + 8); c != kNone && w.nodes < kMaxNodes; c = a.ptr(c + 0xC)) {
            walk_joint(w, c);
        }
    }
    w.depth--;
}

} // namespace

bool arc_info(const uint8_t* b, size_t size, ArcInfo& info)
{
    info = ArcInfo();
    char why[200];
    if (b == nullptr || size < 0x20) {
        info.why = "not an HSD archive";
        return false;
    }
    uint32_t file_size = be32(b), data_size = be32(b + 4), nrel = be32(b + 8), npub = be32(b + 12), next = be32(b + 16);
    uint64_t tables = 0x20ull + data_size + (uint64_t)nrel * 4 + (uint64_t)npub * 8 + (uint64_t)next * 8;
    if (file_size > size || file_size < 0x20 || data_size > file_size || nrel > file_size / 4 || npub > 4096 || next > 4096 || tables > file_size) {
        std::snprintf(why, sizeof why, "not a big-endian HSD archive (header: file size 0x%X, data 0x%X)", file_size, data_size);
        info.why = why;
        return false;
    }
    info.size = file_size;
    info.data = data_size;
    if (next != 0) {
        std::snprintf(why, sizeof why, "the archive names %u external symbol%s; a prop must stand alone", next, next == 1 ? "" : "s");
        info.why = why;
        return false;
    }
    Arc a;
    a.data = b + 0x20;
    a.data_size = data_size;
    const uint8_t* rel = b + 0x20 + data_size;
    a.rel.resize(nrel);
    for (uint32_t i = 0; i < nrel; i++) {
        a.rel[i] = be32(rel + 4 * i);
        if (a.rel[i] + 4 > data_size || (a.rel[i] & 3) != 0) {
            info.why = "a relocation points outside the data";
            return false;
        }
    }
    std::sort(a.rel.begin(), a.rel.end());
    uint32_t strings = (uint32_t)tables, scene = kNone;
    for (uint32_t i = 0; i < npub; i++) {
        const uint8_t* e = rel + nrel * 4 + i * 8;
        uint32_t off = be32(e), name = be32(e + 4);
        if ((uint64_t)strings + name < file_size && off < data_size && file_size - (strings + name) >= 11 &&
            std::memcmp(b + strings + name, "scene_data", 11) == 0) {
            scene = off;
        }
    }
    if (scene == kNone || data_size < 16 || scene > data_size - 16) {
        info.why = "the archive has no scene_data (a model archive of the disc's kind)";
        return false;
    }
    std::vector<uint32_t> sets;
    uint32_t list = a.ptr(scene);
    for (int i = 0; list != kNone && i < kMaxSets; i++) {
        uint32_t ms = a.ptr(list + 4u * (uint32_t)i);
        if (ms == kNone || ms > data_size - 16) {
            break;
        }
        sets.push_back(ms);
    }
    if (sets.empty()) {
        info.why = "the archive's scene_data has no model set";
        return false;
    }
    info.model_sets = (int)sets.size();
    Walk w;
    w.a = &a;
    w.info = &info;
    for (size_t s = 0; s < sets.size(); s++) {
        w.set = (int)s;
        walk_joint(w, a.ptr(sets[s]));
    }
    info.dobjs = (int)info.parts.size();
    if (info.joints == 0) {
        info.why = "the archive's model sets have no joints";
        return false;
    }
    info.ok = true;
    return true;
}

} // namespace tk::s3d

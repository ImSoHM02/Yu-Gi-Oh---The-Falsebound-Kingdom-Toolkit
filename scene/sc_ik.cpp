/*
 * The Scene tab's IK (sc_ik.h).
 *
 * Every step turns one joint by a world-space rotation about its own position: with the joint's world rotation M (its world matrix's
 * columns made orthonormal), a world turn Q is the edit turn X = M^T Q M after the joint's present edit (local = pose * E, so E becomes
 * E * X). After each step the model is posed again by the game's own matrix code and the next step measures that pose, so classical
 * scaling, parents scaled unevenly and the game's own IK joints are taken as they are rather than modelled.
 *
 * Two bones: the root and the middle joint (the chain joint farthest from the root-end line: twist and helper joints between them are
 * skipped) are turned so that the middle joint lands where the triangle of the two bone lengths puts it, in the plane of the root, the
 * target and the pole, and the end on the target. A target out of reach straightens the limb towards it (the distance is clamped just
 * below full reach, so the bend never flips). A few rounds absorb what one round leaves (bones that are not straight segments).
 * CCD: from the joint next to the end up to the root, each joint turns so that the end points at the target, until it is close enough.
 */
#include "sc_ik.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>


namespace tk {
namespace {

struct V3 {
    float x = 0, y = 0, z = 0;
};

V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
V3 operator*(V3 a, float k) { return { a.x * k, a.y * k, a.z * k }; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 norm(V3 a)
{
    float l = len(a);
    return l > 1e-20f ? a * (1.0f / l) : V3{};
}
bool finite(V3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

V3 pos(const std::vector<float>& w, int j)
{
    const float* m = &w[(size_t)j * 16];
    return { m[12], m[13], m[14] };
}

/* The joint's world rotation, orthonormal (row-major 3x3). False for a joint scaled to nothing along an axis. */
bool world_rot(const std::vector<float>& w, int j, float M[9])
{
    const float* m = &w[(size_t)j * 16];
    V3 c0{ m[0], m[1], m[2] }, c1{ m[4], m[5], m[6] }, c2{ m[8], m[9], m[10] };
    float l0 = len(c0), l1 = len(c1), l2 = len(c2);

    if (!(l0 > 1e-6f && l1 > 1e-6f && l2 > 1e-6f) || !finite(c0) || !finite(c1) || !finite(c2)) {
        return false;
    }
    V3 e0 = c0 * (1.0f / l0);
    V3 e1 = c1 - e0 * dot(c1, e0);
    if (len(e1) < 1e-6f * l1) {
        return false;
    }
    e1 = norm(e1);
    V3 e2 = cross(e0, e1);
    if (dot(e2, c2) < 0) {
        e2 = e2 * -1.0f; /* a mirrored joint: X = M^T Q M is still a rotation */
    }
    const V3 cols[3] = { e0, e1, e2 };
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) {
            const V3& c = cols[k];
            M[r * 3 + k] = r == 0 ? c.x : r == 1 ? c.y : c.z;
        }
    }
    return true;
}

/* The rotation that turns direction u into direction v (row-major 3x3). */
void rot_between(V3 u, V3 v, float Q[9])
{
    u = norm(u);
    v = norm(v);
    V3 a = cross(u, v);
    float s = len(a), c = dot(u, v);
    float axis[3];

    if (s < 1e-7f) {
        if (c > 0) {
            static const float I[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
            std::memcpy(Q, I, sizeof(I));
            return;
        }
        V3 p = std::fabs(u.x) < 0.9f ? cross(u, V3{ 1, 0, 0 }) : cross(u, V3{ 0, 1, 0 });
        a = norm(p);
        s = 0;
        c = -1;
    } else {
        a = a * (1.0f / s);
    }
    axis[0] = a.x;
    axis[1] = a.y;
    axis[2] = a.z;
    mv_axis_angle_mtx(axis, std::atan2(s, c) * 57.29577951308232f, Q);
}

void transpose(const float a[9], float t[9])
{
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) {
            t[k * 3 + r] = a[r * 3 + k];
        }
    }
}

/* Turns joint j by the world rotation Q (about its own position). */
bool turn_joint(std::vector<MvJointEdit>& edits, const std::vector<float>& w, int j, const float Q[9])
{
    float M[9], Mt[9], t[9], X[9], E[9], out[9];

    if (!world_rot(w, j, M)) {
        return false;
    }
    transpose(M, Mt);
    mv_mtx3_mul(Mt, Q, t);
    mv_mtx3_mul(t, M, X);
    mv_euler_to_mtx(edits[(size_t)j].rot, E);
    mv_mtx3_mul(E, X, out);
    float deg[3];
    mv_mtx_to_euler(out, deg);
    if (!std::isfinite(deg[0]) || !std::isfinite(deg[1]) || !std::isfinite(deg[2])) {
        return false;
    }
    for (int k = 0; k < 3; k++) {
        edits[(size_t)j].rot[k] = std::fabs(deg[k]) < 1e-5f ? 0.0f : deg[k];
    }
    return true;
}

float chain_length(const std::vector<int>& ch, const std::vector<float>& w)
{
    float l = 0;
    for (size_t i = 1; i < ch.size(); i++) {
        l += len(pos(w, ch[i]) - pos(w, ch[i - 1]));
    }
    return l;
}

} // namespace

std::vector<int> ik_chain(MvModel* m, int root, int end)
{
    std::vector<int> ch;

    for (int j = end; j >= 0; j = mv_model_joint_parent(m, j)) {
        ch.push_back(j);
        if (j == root) {
            std::reverse(ch.begin(), ch.end());
            return ch;
        }
    }
    return {};
}

std::vector<int> ik_ancestors(MvModel* m, int end)
{
    std::vector<int> a;

    for (int j = mv_model_joint_parent(m, end); j >= 0; j = mv_model_joint_parent(m, j)) {
        a.push_back(j);
    }
    return a;
}

bool ik_joint_fixed(MvModel* m, int j)
{
    return !mv_model_joint_editable(m, j) || mv_model_joint_game_ik(m, j) == 1;
}

int ik_suggest_root(MvModel* m, int end, int bones, const std::vector<float>& w)
{
    int n = mv_model_joint_count(m), counted = 0, best = -1;

    if (end < 0 || end >= n || w.size() < (size_t)n * 16) {
        return -1;
    }
    float scale = 0;
    for (int j = mv_model_joint_parent(m, end), c = end; j >= 0; c = j, j = mv_model_joint_parent(m, j)) {
        scale = std::max(scale, len(pos(w, c) - pos(w, j)));
    }
    float eps = std::max(scale * 1e-3f, 1e-5f);
    for (int c = end, j = mv_model_joint_parent(m, end); j >= 0; c = j, j = mv_model_joint_parent(m, j)) {
        if (len(pos(w, c) - pos(w, j)) > eps) {
            counted++;
        }
        if (counted >= bones && !ik_joint_fixed(m, j)) {
            /* a joint sitting on its parent: take the topmost of the pile, which carries the bone */
            int p = mv_model_joint_parent(m, j);
            while (p >= 0 && len(pos(w, j) - pos(w, p)) <= eps && !ik_joint_fixed(m, p)) {
                j = p;
                p = mv_model_joint_parent(m, j);
            }
            return j;
        }
        best = ik_joint_fixed(m, j) ? best : j;
    }
    return best;
}

int ik_middle(MvModel* m, const IkChain& c, const std::vector<float>& w)
{
    std::vector<int> ch = ik_chain(m, c.root, c.end);
    if (ch.size() < 3) {
        return -1;
    }
    V3 a = pos(w, c.root), e = pos(w, c.end), d = norm(e - a);
    float total = chain_length(ch, w), run = 0, best_d = -1, best_half = 1e30f;
    int best = -1, half = -1;
    for (size_t i = 1; i + 1 < ch.size(); i++) {
        int j = ch[i];
        run += len(pos(w, j) - pos(w, ch[i - 1]));
        if (ik_joint_fixed(m, j)) {
            continue;
        }
        V3 p = pos(w, j) - a;
        float off = len(p - d * dot(p, d));
        if (off > best_d) {
            best_d = off;
            best = j;
        }
        if (std::fabs(run - total * 0.5f) < best_half) {
            best_half = std::fabs(run - total * 0.5f);
            half = j;
        }
    }
    /* a straight limb: the joint halfway along it */
    return best_d > total * 1e-3f ? best : half;
}

void ik_default_pole(MvModel* m, const IkChain& c, const std::vector<float>& w, const float fallback[3], float pole[3])
{
    int mid = ik_middle(m, c, w);
    V3 a = pos(w, c.root), e = pos(w, c.end);
    V3 b = mid >= 0 ? pos(w, mid) : (a + e) * 0.5f;
    V3 d = norm(e - a);
    float reach = len(b - a) + len(e - b);
    V3 off = (b - a) - d * dot(b - a, d);

    if (len(off) <= reach * 1e-3f) {
        V3 f{ fallback[0], fallback[1], fallback[2] };
        off = (f - a) - d * dot(f - a, d);
    }
    V3 p = b + norm(off) * std::max(reach * 0.5f, 1e-3f);
    pole[0] = p.x;
    pole[1] = p.y;
    pole[2] = p.z;
}

IkResult ik_solve(MvModel* m, std::vector<MvJointEdit>& edits, const IkChain& c, const IkPoseFn& pose)
{
    IkResult r;
    std::vector<float> w;
    std::vector<int> ch = ik_chain(m, c.root, c.end);
    V3 t{ c.target[0], c.target[1], c.target[2] };

    if (ch.size() < 2 || !finite(t)) {
        r.note = "the root is not above the end joint";
        return r;
    }
    if (!pose(edits, w)) {
        r.note = "the model has no pose";
        return r;
    }
    std::vector<MvJointEdit> start = edits;
    r.reach = chain_length(ch, w);
    float tol = std::max(r.reach * 1e-3f, 1e-4f);
    int mid = c.solver == IK_TWO_BONE ? ik_middle(m, c, w) : -1;
    bool two = c.solver == IK_TWO_BONE && mid >= 0 && !ik_joint_fixed(m, c.root);

    if (two) {
        float l1 = len(pos(w, mid) - pos(w, c.root)), l2 = len(pos(w, c.end) - pos(w, mid));
        if (l1 < tol || l2 < tol) {
            two = false; /* a bone of no length: CCD below */
            r.note = "a bone has no length: turned joint by joint";
        }
    }
    if (two) {
        V3 pl{ c.pole[0], c.pole[1], c.pole[2] };
        for (int round = 0; round < 6; round++) {
            V3 a = pos(w, c.root), b = pos(w, mid), e = pos(w, c.end);
            float l1 = len(b - a), l2 = len(e - b);
            float d = len(t - a), dmax = l1 + l2, dmin = std::fabs(l1 - l2);
            V3 dir = d > 1e-9f ? norm(t - a) : norm(e - a);
            r.out_of_reach = d > dmax * (1.0f - 1e-5f) || d < dmin;
            d = std::min(std::max(d, dmin + dmax * 1e-4f), dmax * (1.0f - 1e-5f));
            V3 perp = (pl - a) - dir * dot(pl - a, dir);
            if (len(perp) < 1e-6f * dmax) {
                perp = (b - a) - dir * dot(b - a, dir);
            }
            if (len(perp) < 1e-6f * dmax) {
                perp = std::fabs(dir.y) < 0.9f ? cross(dir, V3{ 0, 1, 0 }) : cross(dir, V3{ 1, 0, 0 });
            }
            perp = norm(perp);
            float ca = std::min(1.0f, std::max(-1.0f, (l1 * l1 + d * d - l2 * l2) / (2.0f * l1 * d)));
            float sa = std::sqrt(std::max(0.0f, 1.0f - ca * ca));
            V3 b2 = a + (dir * ca + perp * sa) * l1;
            V3 e2 = a + dir * d;
            float Q[9];

            rot_between(b - a, b2 - a, Q);
            turn_joint(edits, w, c.root, Q);
            pose(edits, w);
            V3 bn = pos(w, mid);
            rot_between(pos(w, c.end) - bn, e2 - bn, Q);
            turn_joint(edits, w, mid, Q);
            pose(edits, w);
            r.steps = round + 1;
            r.error = len(pos(w, c.end) - t);
            if (len(pos(w, c.end) - e2) < tol) {
                break;
            }
        }
    }
    if (two && !r.out_of_reach && len(pos(w, c.end) - t) > tol) {
        two = false; /* the bones are not rigid (game IK joints, unevenly scaled parents...): joint by joint from here */
        r.note = "finished joint by joint";
    }
    if (!two) {
        float last = 1e30f;
        for (int sweep = 0; sweep < 100; sweep++) {
            for (size_t i = ch.size() - 1; i-- > 0;) {
                int j = ch[i];
                if (ik_joint_fixed(m, j)) {
                    continue;
                }
                V3 p = pos(w, j), e = pos(w, c.end);
                if (len(e - p) < tol || len(t - p) < tol) {
                    continue;
                }
                float Q[9];
                rot_between(e - p, t - p, Q);
                bool turned = turn_joint(edits, w, j, Q);
                if (std::getenv("SCENE_TRACE")) {
                    std::printf("[ik] sweep %d joint %d turned %d |e-p| %.3f |t-p| %.3f error %.3f\n", sweep, j, turned ? 1 : 0, len(e - p), len(t - p), len(e - t));
                }
                if (turned) {
                    pose(edits, w);
                }
            }
            r.steps = sweep + 1;
            r.error = len(pos(w, c.end) - t);
            if (r.error < tol || last - r.error < tol * 1e-3f) {
                break; /* there, or it no longer gets closer (a target out of its reach) */
            }
            last = r.error;
        }
        r.out_of_reach = r.out_of_reach || len(t - pos(w, c.root)) > r.reach;
    }
    r.error = len(pos(w, c.end) - t);
    r.ok = std::isfinite(r.error);
    for (const MvJointEdit& e : edits) {
        if (!std::isfinite(e.rot[0]) || !std::isfinite(e.rot[1]) || !std::isfinite(e.rot[2])) {
            r.ok = false;
        }
    }
    if (!r.ok) {
        edits = start; /* never leave a broken pose behind */
        pose(edits, w);
        r.note = "the solve gave no finite pose; nothing was changed";
    }
    return r;
}

} // namespace tk

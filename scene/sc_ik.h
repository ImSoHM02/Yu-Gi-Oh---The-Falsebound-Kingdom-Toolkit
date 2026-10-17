/*
 * The Scene tab's IK (sc_ik.cpp): a hand or foot dragged to a point, the limb following. The solver only writes ordinary joint turns
 * (MvJointEdit), measured against the pose the game's own matrix code builds after every step, so whatever it does saves in scene files
 * and presets and can be fine-tuned with the rings afterwards.
 */
#ifndef SC_IK_H
#define SC_IK_H

#include <functional>
#include <string>
#include <vector>

#include "mv_stage.h"

namespace tk {

enum IkSolver { IK_TWO_BONE = 0, IK_CCD = 1 };

struct IkChain {
    int end = -1;              /* the joint that goes to the target (a hand, a foot) */
    int root = -1;             /* the first joint the solver may turn (an upper arm, a thigh) */
    int solver = IK_TWO_BONE;
    float target[3] = { 0, 0, 0 };
    float pole[3] = { 0, 0, 0 }; /* a point the middle joint (elbow, knee) bends towards (two-bone) */
    bool pinned = false;       /* solved again whenever the pose changes, so the end stays at the target */
};

struct IkResult {
    float error = 0;           /* distance from the end joint to the target after the solve */
    float reach = 0;           /* the chain's full length (root to end along its bones) */
    bool out_of_reach = false;
    bool ok = false;
    int steps = 0;
    std::string note;
};

/* Poses the model with the given edits and returns the joints' world matrices (column-major 4x4 per joint). */
using IkPoseFn = std::function<bool(const std::vector<MvJointEdit>& edits, std::vector<float>& worlds)>;

/* The joints from `root` to `end` (root first), or empty when `root` is not an ancestor of `end`. */
std::vector<int> ik_chain(MvModel* m, int root, int end);
/* The ancestors of `end` the user can choose as the root (nearest first). */
std::vector<int> ik_ancestors(MvModel* m, int end);
/* A root `bones` real bones above `end` (joints sitting on their child, at the same place, are not counted). */
int ik_suggest_root(MvModel* m, int end, int bones, const std::vector<float>& worlds);
/* Joints the solver leaves alone: the game's own IK joints (their turns come from its solver), joints that cannot be edited. */
bool ik_joint_fixed(MvModel* m, int j);
/* A pole on the side the middle joint bends to now (or, for a straight limb, towards `fallback`). */
void ik_default_pole(MvModel* m, const IkChain& c, const std::vector<float>& worlds, const float fallback[3], float pole[3]);
/* The middle joint the two-bone solver bends (the chain joint farthest from the root-end line). */
int ik_middle(MvModel* m, const IkChain& c, const std::vector<float>& worlds);

/* Solves the chain: changes `edits` of its joints only. */
IkResult ik_solve(MvModel* m, std::vector<MvJointEdit>& edits, const IkChain& c, const IkPoseFn& pose);

} // namespace tk

#endif

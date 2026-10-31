/*
 * Effect skins (the Effect skins tab, skins_tab.cpp): pictures of their own for the battle effect textures and a colour tint, used
 * while a monster's attack effects run, and the choice of a monster's basic-attack effect. Mod folder only (the game on a disc has
 * neither):
 *
 *     data/effect_skins.toml        [effect_skin.<name>] texture.<n> = "...", tint, hue, tint_screen, tint_models, basic, special;
 *                                   [monster.<id>] basic_effect = <module>, effect_skin = "<name>"
 *     skins/<name>/texture<n>.png   the skin's pictures
 *
 * New monsters take `basic_effect` and `effect_skin` in their own entry (newmon.h).
 */
#ifndef TK_FXSKIN_H
#define TK_FXSKIN_H

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "fkd.h"

namespace tk {

#define FXSKIN_TEXTURES 66      /* the battle effect texture set, Texture/EFFECT.MRG: images 0..65 */
#define FXSKIN_MONSTER_LAST 186 /* retail monsters a skin or a module can be given to */
#define FXSKIN_PNG_MAX (8u << 20)
#define FXSKIN_TOML_FILE "data/effect_skins.toml"

struct FxSkin {
    std::string name;
    std::map<int, std::vector<uint8_t>> textures; /* image n -> PNG bytes */
    std::map<int, std::string> tex_from;
    bool has_tint = false;
    int tint[4] = { 255, 255, 255, 255 };
    float hue = 0.0f;
    bool tint_screen = true, tint_models = true, basic = true, special = true;
};

/* A retail monster's attack effects: its basic-attack module (-1: its own) and its skin ("" none). */
struct FxMonster {
    int monster = 0;
    int basic_effect = -1;
    std::string skin;
};

struct FxSet {
    std::vector<FxSkin> skins;
    std::vector<FxMonster> monsters;
};

struct FxIssue {
    int level = 2; /* 1 warning, 2 error */
    std::string text;
};

/* Checks a PNG for a skin texture (decodes, sides powers of two from 4 to 1024, at most 8 MB); its size. */
bool fxskin_png_ok(const std::vector<uint8_t>& png, int* w, int* h, std::string& why);
std::vector<FxIssue> fxskin_check(const FxSet& s);
std::string fxskin_toml(const FkdDb* db, const FxSet& s);
std::vector<uint8_t> fxskin_bundle(const FkdDb* db, const FxSet& s);
const char* fxskin_patch_path(); /* "mod:skins" */
uint64_t fxskin_hash(const FxSet& s);
/* Reads data/*.toml's [effect_skin.*] sections and the basic_effect / effect_skin members of [monster.N] back, with the pictures. */
bool fxskin_read_mod(const std::string& dir, FxSet& out, std::string& why);

} // namespace tk

#endif

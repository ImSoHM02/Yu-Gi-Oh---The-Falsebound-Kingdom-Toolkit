/*
 * fk_event: the 21 commands of the cut-scene player. Lengths and meanings come from the player's handlers (the handler table is indexed
 * by the opcode byte; each handler reads its operands and returns the next command). EVENTS.md "Command reference" is written from
 * this table (`fk_event ops --markdown`).
 */
#include "fke.h"

#include <ctype.h>
#include <string.h>

static const FksSym load_kinds[] = {
    { 0, "model" }, { 1, "system" }, { 2, "picture" }, { 3, "minimap" }, { 4, "event" }, { 5, "effect" }, { 6, "general" },
    { 7, "module_b" }, { 8, "module_z" }, { 9, "map" }, { 0, NULL },
};
static const FksSym unload_kinds[] = {
    { 0, "model" }, { 1, "system" }, { 2, "picture" }, { 3, "minimap" }, { 4, "event" }, { 5, "effect" }, { 6, "general" }, { 0, NULL },
};
static const FksSym pic_kinds[] = {
    { 0, "model" }, { 1, "system" }, { 2, "picture" }, { 3, "minimap" }, { 4, "event" }, { 5, "effect" }, { 6, "general" }, { 0, NULL },
};
static const FksSym wait_modes[] = {
    { 0, "frame" }, { 1, "load" }, { 2, "curtain" }, { 3, "picture" }, { 4, "window" }, { 5, "button" }, { 6, "anim" }, { 7, "frames" },
    { 8, "close" }, { 0, NULL },
};
static const FksSym all_255[] = { { 255, "all" }, { 0, NULL } };
static const FksSym none_255[] = { { 255, "none" }, { 0, NULL } };
static const FksSym msg_none[] = { { 0xFFFF, "none" }, { 0, NULL } };
static const FksSym stop_255[] = { { 255, "stop" }, { 0, NULL } };
static const FksSym anim_modes[] = { { 0, "both" }, { 1, "default" }, { 2, "fade" }, { 3, "play" }, { 4, "none" }, { 0, NULL } };
static const FksSym fade_modes[] = { { 0, "stop" }, { 1, "keep" }, { 0, NULL } };

static const FkeOp ops[FKE_OP_COUNT] = {
    { 0, 4, FKE_NEXT, 3, "load",
      "Loads something for the scene. kind=model: slot 0x14 and up takes member `id` (0..23) of Model/SCENE.MRG into model slot `slot` "
      "(read into the scene arena), a lower slot loads model `id`; kind=system..general: image group `slot` of that asset kind gets asset "
      "`id` (kind=event takes a Texture/EVENT.MRG group: id 0x17, 0x19, 0x65, 0xCA..0xCE or 0x190 only); kind=module_b / module_z: loads "
      "effect module `slot` (module_b also gives sound group `id`+1 the bank `slot`+1); kind=map: the map scene's own model (map scene "
      "only).",
      { { "kind", 0, 1, 0, SEM_NUM, load_kinds, "what is loaded" },
        { "slot", 1, 1, 0, SEM_HEX, NULL, "model slot (kind=model), image group (pictures), module number (modules)" },
        { "id", 2, 2, 0, SEM_HEX, NULL, "model id / scene member / asset id / sound group (module_b)" } } },
    { 1, 2, FKE_NEXT, 2, "unload",
      "Frees what load put somewhere: kind=model empties model slot `slot`; kind=system..general releases image group `slot` of that "
      "asset kind.",
      { { "kind", 0, 1, 0, SEM_NUM, unload_kinds, "model, or the asset kind" },
        { "slot", 1, 1, 0, SEM_HEX, NULL, "model slot or image group" } } },
    { 2, 2, FKE_NEXT, 2, "wait",
      "The only command that lets a frame pass. mode=frame: one frame; load: until the loads are done (arg < 10 names one queue, "
      "else all); curtain: until curtain `arg` (< 2, else both) has faded; picture: until picture `arg` (< 10, else all) has faded; "
      "window: until window `arg` (16 and up: all) is still; button: until A is pressed (window `arg` shows the button prompt; plays the "
      "confirm sound); anim: until model slot `arg` finished its animation; frames: `arg` frames (0 never ends); close: A closes the "
      "window that `button` named (portrait windows 0..2 only). Other modes do not wait.",
      { { "mode", 0, 1, 0, SEM_NUM, wait_modes, "what to wait for" },
        { "arg", 1, 1, 0, SEM_NUM, all_255, "window, picture, curtain, queue, model slot or frame count" } }, 1 },
    { 3, 4, FKE_NEXT, 4, "picture",
      "Shows picture `slot` (0..9): image `index` of image group `sub` of asset kind `kind`, full screen, fully visible. kind=model "
      "instead puts model slot `sub` in the scene's draw list at place `slot` (`index` is not read).",
      { { "slot", 0, 1, 0, SEM_NUM, NULL, "picture 0..9 (or draw list place)" },
        { "kind", 1, 1, 0, SEM_NUM, pic_kinds, "asset kind of the picture, or model" },
        { "sub", 2, 1, 0, SEM_HEX, none_255, "image group (or model slot for kind=model)" },
        { "index", 3, 1, 0, SEM_NUM, NULL, "image in the group" } } },
    { 4, 4, FKE_NEXT, 4, "anim",
      "Animates model slot `slot`: sets its direction `dir` (1 forward), then mode=both plays set `set` and makes it the default, default "
      "only sets the default, fade cross-fades to it (10 frames), play plays it at once, none changes only the direction.",
      { { "slot", 0, 1, 0, SEM_HEX, NULL, "model slot" },
        { "mode", 1, 1, 0, SEM_NUM, anim_modes, "how the set is used" },
        { "dir", 2, 1, 0, SEM_NUM, NULL, "play direction (1 forward, 0 stop at the ends)" },
        { "set", 3, 1, 0, SEM_NUM, NULL, "animation set" } } },
    { 5, 3, FKE_NEXT, 3, "joint",
      "Sets (on=1) or clears (on=0) bit `bit` of model slot `slot`'s 256-bit part mask, which picks parts of the model to show or "
      "hide; bit=all sets every bit (on=1) or removes the mask (on=0).",
      { { "slot", 0, 1, 0, SEM_HEX, NULL, "model slot" },
        { "bit", 1, 1, 0, SEM_NUM, all_255, "part number 0..254, or all" },
        { "on", 2, 1, 0, SEM_NUM, NULL, "1 set the bit, 0 clear it" } } },
    { 6, 2, FKE_NEXT, 2, "camera",
      "Plays the camera animation `set` of model slot `slot` (slot=none: back to the scene's own camera).",
      { { "slot", 0, 1, 0, SEM_HEX, none_255, "model slot whose camera is used" },
        { "set", 1, 1, 0, SEM_NUM, NULL, "animation set" } } },
    { 7, 8, FKE_NEXT, 6, "effect",
      "Starts effect `kind`,`id` with `arg`, `b`, `c` in effect place `slot` (0..9). arg=stop instead stops the effect in place `slot`, "
      "or every effect when slot is 10 or more.",
      { { "slot", 0, 1, 0, SEM_NUM, all_255, "effect place 0..9" },
        { "kind", 1, 1, 0, SEM_NUM, NULL, "module kind (0 = b modules, 1 = z modules)" },
        { "id", 2, 1, 0, SEM_NUM, NULL, "module number" },
        { "arg", 3, 1, 0, SEM_NUM, stop_255, "argument (stop = end the effect)" },
        { "b", 4, 2, 0, SEM_HEX, NULL, "argument b" },
        { "c", 6, 2, 0, SEM_HEX, NULL, "argument c" } } },
    { 8, 4, FKE_NEXT, 3, "talk",
      "Shows message `msg` (none: no text) and portrait `face` (none: no portrait) in window `win`; the window cross-fades from what "
      "it showed. win 16 and up clears every window.",
      { { "win", 0, 1, 0, SEM_NUM, all_255, "window 0..15 (0..2: the portrait windows)" },
        { "face", 1, 1, 0, SEM_NUM, none_255, "portrait in the window's image group" },
        { "msg", 2, 2, 0, SEM_MSG, msg_none, "message id of the text bank" } } },
    { 9, 9, FKE_NEXT, 7, "window",
      "Opens window `win` at x,y (its top is drawn 10 pixels higher) with text colour r,g,b; `flags` bit 7 wide frame (608 pixels), "
      "bit 6 closing (slides up and goes), bit 5 word-wrap, bits 0..4 the portrait image group (31 = no frame). win 16 and up resets "
      "every window.",
      { { "win", 0, 1, 0, SEM_NUM, all_255, "window 0..15" },
        { "flags", 1, 1, 0, SEM_HEX, NULL, "0x80 wide, 0x40 closing, 0x20 wrap, low 5 bits image group" },
        { "r", 2, 1, 0, SEM_NUM, NULL, "text colour red (0x80 = normal)" },
        { "g", 3, 1, 0, SEM_NUM, NULL, "green" },
        { "b", 4, 1, 0, SEM_NUM, NULL, "blue" },
        { "x", 5, 2, 1, SEM_NUM, NULL, "left edge, 640 x 480 screen" },
        { "y", 7, 2, 1, SEM_NUM, NULL, "top" } } },
    { 10, 3, FKE_NEXT, 3, "curtain",
      "Sets curtain `n` (0, 1: a full-screen colour) to opacity `alpha` and fades it towards `goal` by 8 a frame (0x80 = opaque).",
      { { "n", 0, 1, 0, SEM_NUM, NULL, "curtain 0 or 1" },
        { "alpha", 1, 1, 0, SEM_HEX, NULL, "opacity now (0..0x80)" },
        { "goal", 2, 1, 0, SEM_HEX, NULL, "opacity to fade to" } } },
    { 11, 4, FKE_NEXT, 4, "curtain_color",
      "Sets the colour of curtain `n`.",
      { { "n", 0, 1, 0, SEM_NUM, NULL, "curtain 0 or 1" },
        { "r", 1, 1, 0, SEM_NUM, NULL, "red" },
        { "g", 2, 1, 0, SEM_NUM, NULL, "green" },
        { "b", 3, 1, 0, SEM_NUM, NULL, "blue" } } },
    { 12, 3, FKE_NEXT, 3, "picture_fade",
      "Sets picture `slot` to opacity `alpha` and fades it towards `goal` by 8 a frame.",
      { { "slot", 0, 1, 0, SEM_NUM, NULL, "picture 0..9" },
        { "alpha", 1, 1, 0, SEM_HEX, NULL, "opacity now (0..0x80)" },
        { "goal", 2, 1, 0, SEM_HEX, NULL, "opacity to fade to" } } },
    { 13, 2, FKE_NEXT, 1, "sound",
      "Plays sound or music `id` (the sound interface's id: 0x1nnn/0x2nnn music and jingles, 0x8nbb/0x9nbb effects).",
      { { "id", 0, 2, 0, SEM_HEX, NULL, "sound id" } } },
    { 14, 6, FKE_NEXT, 4, "sound_fade",
      "Fades sound `id` to volume `vol` over `time`; mode=stop stops it at the end, keep keeps it playing.",
      { { "vol", 0, 1, 0, SEM_NUM, NULL, "volume" },
        { "mode", 1, 1, 0, SEM_NUM, fade_modes, "stop or keep at the end" },
        { "id", 2, 2, 0, SEM_HEX, NULL, "sound id" },
        { "time", 4, 2, 0, SEM_NUM, NULL, "fade time" } } },
    { 15, 2, FKE_JUMP, 1, "jump",
      "Goes on at `target`.",
      { { "target", 0, 2, 0, SEM_TARGET, NULL, "label" } } },
    { 16, 2, FKE_CALL, 1, "call",
      "Runs the commands at `target` until `return`, then goes on (4 levels; a call deeper than that is skipped).",
      { { "target", 0, 2, 0, SEM_TARGET, NULL, "label" } } },
    { 17, 0, FKE_RETURN, 0, "return", "Goes back after the last call (outside a call it does nothing).", { { 0 } } },
    { 18, 0, FKE_END, 0, "end", "The script is over: the windows, pictures and models it opened go with it.", { { 0 } } },
    { 19, 2, FKE_MARK, 1, "mark",
      "Stores `target` as the script's skip point. Nothing in the game reads it: the command can be removed to free 3 bytes.",
      { { "target", 0, 2, 0, SEM_TARGET, NULL, "label" } } },
    { 20, 1, FKE_NEXT, 1, "no_shadow",
      "on=1 skips the shadow pass of the 3D scene while the script runs (0 draws it).",
      { { "on", 0, 1, 0, SEM_NUM, NULL, "1 skip shadows, 0 draw them" } } },
};

const FkeOp* fke_op_by_code(int op)
{
    return op >= 0 && op < FKE_OP_COUNT ? &ops[op] : NULL;
}

int fke_op_is_flow(const FkeOp* op)
{
    return op != NULL && (op->flow == FKE_JUMP || op->flow == FKE_CALL || op->flow == FKE_RETURN || op->flow == FKE_END || op->pause);
}

const FkeOp* fke_op_by_name(const char* name)
{
    int i;

    for (i = 0; i < FKE_OP_COUNT; i++) {
        const char* a = ops[i].name;
        const char* b = name;

        while (*a != '\0' && tolower((unsigned char)*b) == *a) {
            a++;
            b++;
        }
        if (*a == '\0' && *b == '\0') {
            return &ops[i];
        }
    }
    return NULL;
}

int fke_field_get(const FkeField* f, const uint8_t* operands)
{
    int v = f->width == 2 ? (operands[f->off] << 8 | operands[f->off + 1]) : operands[f->off];

    if (f->sgn && f->width == 2 && v >= 0x8000) {
        v -= 0x10000;
    } else if (f->sgn && f->width == 1 && v >= 0x80) {
        v -= 0x100;
    }
    return v;
}

void fke_field_put(const FkeField* f, uint8_t* operands, int value)
{
    if (f->width == 2) {
        operands[f->off] = (uint8_t)((unsigned)value >> 8);
        operands[f->off + 1] = (uint8_t)value;
    } else {
        operands[f->off] = (uint8_t)value;
    }
}

const FkeField* fke_field_by_name(const FkeOp* op, const char* name)
{
    int i;

    for (i = 0; i < op->nf; i++) {
        if (strcmp(op->f[i].name, name) == 0) {
            return &op->f[i];
        }
    }
    return NULL;
}

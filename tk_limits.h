/*
 * What the game allows a mod folder's places, in one place (C and C++): the scene buffer a place's scenery is read into, and the limits
 * on props. The arena and stage engines and the 3D editor's props read these; a disc patch (.fkp, a patched image) keeps the disc's own
 * room for a scenery archive (isotool/fk_mod.c).
 */
#ifndef TK_LIMITS_H
#define TK_LIMITS_H

/* The bytes a place's scenery archive may take (its pieces and its prop groups, each rounded up to 32) when the game reads it from a
 * mod folder (32 MB; a disc patch keeps the disc's 0x1D0000). */
#define FK_SCENE_ROOM 0x2000000u

/* Props, per place, all mods together. */
#define FK_PROPS_PER_PLACE 512
#define FK_PROPS_MONSTERS 16      /* monster props (each animates its skeleton every tick) */
#define FK_PROPS_MESHES 2048      /* meshes (DObjs) of every prop; a single-mesh prop counts one */
#define FK_PROPS_JOINTS 8192      /* joints of every prop; a single-mesh prop counts eight */
#define FK_PROPS_DL_BYTES 8388608u /* display-list bytes of every prop (8 MB: the geometry drawn every frame); a whole asset counts every
                                    * polygon object of its meshes, a single-mesh prop that mesh's (n_display blocks of 32 bytes each) */
#define FK_PROPS_GROUPS 20        /* group numbers 0 to 19; each placed group fills one scenery placement */
#define FK_PROPS_INDEX_MAX 4095   /* prop numbers 0 to 4095 */
#define FK_PROPS_SCALE_MIN 0.001f /* per axis, a minus sign mirrors */
#define FK_PROPS_SCALE_MAX 1000.0f
#define FK_PROPS_POS_MAX 100000.0f /* units from the centre */

#endif

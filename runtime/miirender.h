/* miirender.c: the picture of a Mii's head, from the console's Mii parts. A Mii is given as nn::mii::CharInfo (0x58 bytes). */
#ifndef MIIRENDER_H
#define MIIRENDER_H
#include <stdint.h>
/* where each choice is in nn::mii::CharInfo */
enum {
    MII_SIZE = 0x58, MII_NAME = 0x10, MII_REGION = 0x26, MII_FAVORITE = 0x27, MII_GENDER = 0x28, MII_HEIGHT = 0x29, MII_BUILD = 0x2a,
    MII_FACE = 0x2d, MII_SKIN, MII_WRINKLE, MII_MAKEUP, MII_HAIR, MII_HAIR_COLOR, MII_HAIR_FLIP,
    MII_EYE, MII_EYE_COLOR, MII_EYE_SCALE, MII_EYE_ASPECT, MII_EYE_ROTATE, MII_EYE_X, MII_EYE_Y,
    MII_BROW, MII_BROW_COLOR, MII_BROW_SCALE, MII_BROW_ASPECT, MII_BROW_ROTATE, MII_BROW_X, MII_BROW_Y,
    MII_NOSE, MII_NOSE_SCALE, MII_NOSE_Y, MII_MOUTH, MII_MOUTH_COLOR, MII_MOUTH_SCALE, MII_MOUTH_ASPECT, MII_MOUTH_Y,
    MII_BEARD_COLOR, MII_BEARD, MII_MUSTACHE, MII_MUSTACHE_SCALE, MII_MUSTACHE_Y, MII_GLASS, MII_GLASS_COLOR, MII_GLASS_SCALE, MII_GLASS_Y,
    MII_MOLE, MII_MOLE_SCALE, MII_MOLE_X, MII_MOLE_Y
};
enum { MIIC_SKIN, MIIC_COMMON, MIIC_FAVORITE, MIIC_EYE_R, MIIC_EYE_G, MIIC_EYE_B, MIIC_MOUTH_R, MIIC_MOUTH_G, MIIC_MOUTH_B, MIIC_WRINKLE, MIIC_MOLE, MIIC_NOSELINE, MIIC_N };
typedef struct {
    void (*get)(int what, int index, float rgb[3]);      /* the SDK's colours, as shown on screen (sRGB) */
    int (*rotate)(int brow, int type);                   /* the SDK's turn of each eye (0) / eyebrow (1) type, in 1/32 */
} MiiColours;
typedef struct { float yaw, pitch, x, y, span; uint32_t back; } MiiView;      /* x, y: what is in the middle; span: units from top to bottom (a head is about 100) */
int miirender_open(const char *dir, const MiiColours *col);      /* 1 = the parts are there */
int miirender_draw(const uint8_t *charinfo, const MiiView *view, uint32_t *out_bgra, int w, int h, int pitch_px);
#endif

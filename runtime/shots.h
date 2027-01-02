/* shots.h: screenshots (shots.c): the key's request, the picture's file, and the small copies the menu's Screenshots page shows. */
#ifndef SHOTS_H
#define SHOTS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* any thread */
void shots_request(void);               /* the screenshot key / a controller's Capture button: the next picture is kept */
int shots_key(void);                    /* the key (graphics.ini screenshot_key, F10), 0 = none */
void shots_key_set(int vk);             /* and into graphics.ini */
const char *shots_dir(void);            /* the folder of this game's screenshots */
/* render thread */
int shots_wanted(void);                 /* 1 once for a request */
void shots_give(uint8_t *px, int w, int h, int bgr);      /* the picture, 4 bytes a pixel, rows top first, malloc'ed: written to a file by a thread of its own, then freed */
int shots_news(char *name, int n);      /* 1 once after a picture was written (its file name), -1 once after one could not be */
/* render thread, the Screenshots page */
enum { SHOTS_MOST = 2000, SHOTS_NAME = 128 };
int shots_list(char (*names)[SHOTS_NAME], int most);      /* the files, newest first */
void shots_path(const char *name, char *out, int n);
int shots_delete(const char *name);
/* A small copy of a picture, made by a thread: slot 0 .. SHOTS_SLOTS - 1, asked again every frame. Returns the pixels (RGBA, the slot's size) once, when they
 * are ready (free them with shots_drop_px); NULL meanwhile. state: 0 being made, 1 handed out before, -1 not readable. */
enum { SHOTS_SLOTS = 13 };
uint8_t *shots_small(int slot, const char *name, int w, int h, int *state);
void shots_drop_px(uint8_t *px);
uint8_t *shots_png(const uint8_t *file, int bytes, int *w, int *h);      /* a PNG in memory as RGBA (the menu's logo); shots_drop_px */
#ifdef __cplusplus
}
#endif
#endif

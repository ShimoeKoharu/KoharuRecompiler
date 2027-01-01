/* osk.c's picture over the game, for other full-screen pages (miimaker.c): open, draw, show, wait, close. Game thread only. */
#ifndef OSK_CANVAS_H
#define OSK_CANVAS_H
#include <stdint.h>
#include <wchar.h>
enum { CV_W = 1920, CV_H = 1080 };
enum { CV_LEFT = 0, CV_CENTER = 1, CV_RIGHT = 2 };      /* text; always in the middle of its height */
int cv_open(void);                                 /* 0 = no renderer that can show it */
void cv_close(void);
uint32_t *cv_pixels(void);                         /* CV_W x CV_H, 0xRRGGBB */
void cv_fill(int x, int y, int w, int h, uint32_t rgb);
void cv_box(int x, int y, int w, int h, int corner, uint32_t fill, uint32_t edge, int pen);
void cv_text(int px, int heavy, uint32_t rgb, int x, int y, int w, int h, const wchar_t *s, int how);
void cv_show(void);                                /* what was drawn goes on the screen */
int cv_key(unsigned *msg, unsigned *key);          /* the next key of the PC keyboard: 1, or 0 when there is none */
uint64_t cv_wait(void);                            /* a sixtieth of a second, keeping the game's last frame on screen; the controllers' buttons */
int cv_mouse(float *x, float *y, int *buttons);    /* on the picture; 0 = not there */
void cv_dump(const char *bmp);
#endif

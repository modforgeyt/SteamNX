/* SteamNX - drawing helpers. LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#ifndef STEAMNX_UI_H
#define STEAMNX_UI_H
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

#define SW 1280
#define SH 720

extern SDL_Renderer *ren;
/* f_tile wraps centred; the others wrap left. */
extern TTF_Font *f_title, *f_big, *f_mid, *f_small, *f_tiny, *f_bold, *f_tile;
extern Uint32 frame_no;

extern const SDL_Color C_TEXT, C_DIM, C_FAINT, C_ACCENT, C_WARN, C_BAD, C_GOOD, C_DARK, C_WHITE;

int ui_init(SDL_Renderer *r, const void *font, int size);
void ui_quit(void);

enum { AL_LEFT, AL_CENTER, AL_RIGHT };
/* One line. x is the left edge, centre or right edge by align. maxw > 0 cuts
 * the text with "..." to fit. Returns the width drawn. */
int text(TTF_Font *f, int x, int y, SDL_Color c, int align, int maxw, const char *fmt, ...)
    __attribute__((format(printf, 7, 8)));
/* Wrapped to wrap pixels. Returns the height drawn. */
int text_wrap(TTF_Font *f, int x, int y, SDL_Color c, int wrap, const char *fmt, ...)
    __attribute__((format(printf, 6, 7)));
int text_width(TTF_Font *f, const char *s);

void fill(int x, int y, int w, int h, SDL_Color c);
void rrect(int x, int y, int w, int h, int r, SDL_Color c);
/* Soft shadow under a rounded box. */
void shadow(int x, int y, int w, int h, int r, int strength);
/* A colour fading in from transparent: down = top to bottom, else left to right. */
void ramp(int x, int y, int w, int h, SDL_Color c, int down, int reverse);
void progress(int x, int y, int w, int h, double frac, SDL_Color c);
/* A controller button picture: "A", "B", "X", "Y", "L", "R", "ZR", "+", "-". Returns its width. */
int button_glyph(int x, int y, const char *b);
/* The bar of button hints at the bottom: label pairs, button then meaning. */
void hint_bar(const char *const *pairs, int n);
/* A loading spinner centred on x, y. */
void spinner(int x, int y, int r);
SDL_Color with_alpha(SDL_Color c, int a);
/* A steady muted colour for a game without cover art. */
SDL_Color app_color(uint32_t app, int light);
/* Copies tex into the box, cropping so it fills it (cover) without stretching. */
void copy_cover(SDL_Texture *tex, int x, int y, int w, int h, int alpha);

/* Touch: boxes drawn this frame that can be tapped. */
void hit(int id, int x, int y, int w, int h);
void hits_begin(void);
int hit_test(int x, int y); /* against last frame's boxes; -1 if none */
#endif

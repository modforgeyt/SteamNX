/* SteamNX - game cover art. LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#ifndef STEAMNX_COVERS_H
#define STEAMNX_COVERS_H
#include <SDL2/SDL.h>
#include <stdint.h>

enum cover_kind { COVER_NONE, COVER_PORTRAIT, COVER_HEADER, COVER_ICON };
struct cover { enum cover_kind kind; SDL_Texture *tile, *backdrop; };

/* Starts the loader threads. Covers are cached under root/steam/covers.
 * full_memory: started as a game, not from the album, so more can be kept. */
int covers_start(const char *root, int full_memory);
void covers_stop(void);
/* Call once a frame on the render thread, before drawing. */
void covers_frame(void);
/* Asks for these games' covers, most wanted first. Replaces the last list. */
void covers_want(const uint32_t *apps, const char (*icons)[41], size_t n);
/* The whole library, prepared on the SD card in the background after the
 * covers on screen. Replaces the last list. */
void covers_prefetch(const uint32_t *apps, const char (*icons)[41], size_t n);
/* Pauses (0) or resumes (1) that background work, e.g. during a game download. */
void covers_background(int on);
/* NULL while loading; kind COVER_NONE when there's no art. */
const struct cover *covers_get(uint32_t app);
#endif

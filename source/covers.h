/* SteamNX - game cover art. LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#ifndef STEAMNX_COVERS_H
#define STEAMNX_COVERS_H
#include <SDL2/SDL.h>
#include <stdint.h>

enum cover_kind { COVER_NONE, COVER_PORTRAIT, COVER_HEADER, COVER_ICON };
struct cover { enum cover_kind kind; SDL_Texture *tile, *backdrop; };

/* Starts the loader thread. Covers are cached under root/steam/covers. */
int covers_start(const char *root);
void covers_stop(void);
/* Call once a frame on the render thread, before drawing. */
void covers_frame(void);
/* Asks for these games' covers, most wanted first. Replaces the last list. */
void covers_want(const uint32_t *apps, const char (*icons)[41], size_t n);
/* NULL while loading; kind COVER_NONE when there's no art. */
const struct cover *covers_get(uint32_t app);
#endif

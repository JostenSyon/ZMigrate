/* Dichiarazioni minime di SDL2_image (vedi SDL_ttf.h in questa cartella). */
#ifndef R36S_COMPAT_SDL_IMAGE_H
#define R36S_COMPAT_SDL_IMAGE_H
#include <SDL.h>
#define IMG_INIT_JPG 0x00000001
#define IMG_INIT_PNG 0x00000002
extern int IMG_Init(int flags);
extern void IMG_Quit(void);
extern SDL_Surface *IMG_Load(const char *file);
#endif

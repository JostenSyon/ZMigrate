/* Dichiarazioni minime di SDL2_ttf: sulla console R36S c'e' la libreria (.so.0) ma non gli header.
 * Si usa solo con -Iui/compat quando gli header veri mancano. Le firme sono quelle stabili di SDL2_ttf 2.x. */
#ifndef R36S_COMPAT_SDL_TTF_H
#define R36S_COMPAT_SDL_TTF_H
#include <SDL.h>
typedef struct _TTF_Font TTF_Font;
extern int TTF_Init(void);
extern void TTF_Quit(void);
extern TTF_Font *TTF_OpenFont(const char *file, int ptsize);
extern void TTF_CloseFont(TTF_Font *font);
extern int TTF_FontHeight(const TTF_Font *font);
extern int TTF_FontLineSkip(const TTF_Font *font);
extern int TTF_SizeUTF8(TTF_Font *font, const char *text, int *w, int *h);
extern SDL_Surface *TTF_RenderUTF8_Blended(TTF_Font *font, const char *text, SDL_Color fg);
#endif

/* Migra scheda SD (ZMigrate): migra la scheda dello slot 1 su una piu' grande nello slot 2, nello stile nativo di ZyperOS.
 * 640x480, solo tasti. Questa e' la DEMO GRAFICA: dati finti, nessuna scrittura su nessun dispositivo. La logica (controlli,
 * tabella, selezione, barra) sta in migrate_logic.h, gia' provata dai test.
 *
 *   A  seleziona / apre la cartella     X  avanti     B  indietro / annulla (mai conferma)
 *
 * Tema: come Files (R36S_ACCENT, R36S_THEME_DEFAULT, R36S_TONE, R36S_CORNERS dal launcher; Auto/Chiaro/Scuro/Cartone).
 * Prove senza console: MIGRATE_SHOT=file.bmp (disegna senza finestra), MIGRATE_KEYS="a,down,x,..." (tasti prima dello scatto;
 * anche "prog:fase:%" per la pagina di avanzamento, "done", "err"), MIGRATE_THEME=0..3, MIGRATE_LANG=it|en,
 * MIGRATE_DEST=ok|small|none (scheda di destinazione finta), MIGRATE_DEMO=1 (nella console: l'avanzamento scorre da solo). */
#define _GNU_SOURCE
#include <SDL.h>
#include <SDL_ttf.h>
#include <math.h>
#include <limits.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include "pad.h"
#include "migrate_logic.h"
#include "anim.h"

#define W 640
#define H 480
static int cv_w = W, cv_h = H, cv_ox = 0, cv_oy = 0;   /* la scena e' 640x480 (4:3), messa al centro di una tela con la forma dello schermo vero */
#define ZU(n) ((int)((n) * 0.625f + 0.5f))   /* la tela di ZyperOS e' 1024x768: 640x480 = 0,625 px per unita' */
#define RGB(r, g, b) ((SDL_Color){(r), (g), (b), 255})
#define ZHEX(v) RGB((v) >> 16, ((v) >> 8) & 255, (v) & 255)
#define ZROWS 6
#define ZROW_H ZU(72)

static SDL_Renderer *ren;
static TTF_Font *zf_title, *zf_head, *zf_row, *zf_meta, *zf_small, *zf_tiny;   /* title 38, label 34, menu 31, meta 23, support 18, chrome 15 */
static SDL_Color Z_BG, Z_PANEL, Z_TEXT, Z_SUB, Z_SOFT, Z_LINE, Z_BADGE, Z_PILL, Z_PILLT, Z_OK, Z_WARN, Z_TRACK, Z_INK;
static SDL_Color accent = {190, 242, 60, 255};
static int z_dark = 0, square = 0, tone = 0;
static SDL_Surface *shot_surf = NULL;
static char appdir[PATH_MAX] = ".";

/* ---------- lingua ---------- */
enum { S_LANG, S_AUTO, S_ABOUT, S_AB_BY, S_AB_TXT, S_AB_SRC, S_VFULL, S_VSLOW, S_READING, S_K_RETRY, S_OFFING, S_TITLE, S_NEWC, S_INTRO, S_INTRO2, S_SRC, S_DST, S_CONTENT, S_CHECKS, S_OK_BIGGER, S_OK_UNMOUNTED, S_BATT, S_WIPE, S_K_NEXT, S_K_BACK, S_K_SELECT, S_K_OPEN, S_HOLD, S_K_EXIT,
       S_K_CANCEL, S_K_FOLD, S_K_OFF, S_PICK, S_G_SYS, S_G_SET, S_G_DAT, S_I_SYS, S_I_SET, S_SRCCAP, S_SELCAP, S_MISSING, S_NOSYS,
       S_C1_T, S_C1_X, S_C_GO, S_C_GO2, S_C2_T, S_C2_X, S_P_CLONE, S_P_COPY, S_P_VERIFY, S_P_NOOFF, S_D_T, S_D_X, S_E_T, S_E_X,
       S_X_SMALL, S_X_NONE, S_NOTREADY, S_X_BATT, S_X_OTHER, S_PART1, S_PARTN, S_EMPTY, S_USED, S_CARD, S_COUNT };
static const char *STR[S_COUNT][2] = {
    [S_TITLE] = {"Migrate SD Card", "Migra scheda SD"}, [S_NEWC] = {"New", "Nuova"},
    [S_INTRO] = {"Move everything to a bigger micro SD card, with no PC and no hassle.", "Passa a una micro SD più capiente, senza PC e senza complicazioni."},
    [S_INTRO2] = {"Put the new card in slot 2 and follow the steps.", "Metti la nuova scheda nello slot 2 e segui i passaggi."},
    [S_SRC] = {"Source (slot 1)", "Origine (slot 1)"}, [S_DST] = {"Destination (slot 2)", "Destinazione (slot 2)"},
    [S_CONTENT] = {"Current contents", "Contenuto attuale"}, [S_CHECKS] = {"Status", "Stato"},
    [S_OK_BIGGER] = {"Ready", "Pronta"}, [S_OK_UNMOUNTED] = {"Bigger than the source · unmounted", "Più grande dell'origine · smontata"},
    [S_BATT] = {"Battery %d%%", "Batteria %d%%"},
    [S_WIPE] = {"Only the card in slot 2 will be erased. Your current card stays as it is.", "Verrà cancellata solo la scheda nello slot 2. Quella attuale resta com'è."},
    [S_K_NEXT] = {"Next", "Avanti"}, [S_K_BACK] = {"Back", "Indietro"}, [S_K_SELECT] = {"Select", "Seleziona"}, [S_K_OPEN] = {"Open", "Apri"}, [S_HOLD] = {"Hold A", "Tieni A"},
    [S_K_EXIT] = {"Exit", "Esci"}, [S_K_CANCEL] = {"Cancel", "Annulla"}, [S_K_FOLD] = {"Close", "Chiudi"}, [S_K_OFF] = {"Power Off", "Spegni ora"}, [S_LANG] = {"Language", "Lingua"}, [S_AUTO] = {"Auto", "Automatica"}, [S_ABOUT] = {"About", "Info"}, [S_AB_BY] = {"by JostenSyon", "di JostenSyon"}, [S_AB_TXT] = {"Moves everything from your ZyperOS micro SD card to a bigger one, with no PC. Part of R36S Store.", "Passa tutto dalla micro SD di ZyperOS a una più capiente, senza PC. Fa parte di R36S Store."}, [S_AB_SRC] = {"github.com/JostenSyon/r36s-store", "github.com/JostenSyon/r36s-store"}, [S_VFULL] = {"Full data check", "Verifica dei dati"}, [S_VSLOW] = {"Slower", "Più lento"}, [S_READING] = {"Reading the cards...", "Leggo le schede..."}, [S_K_RETRY] = {"Retry", "Riprova"}, [S_OFFING] = {"Turning off...", "Spegnimento..."},
    [S_PICK] = {"What to Bring", "Cosa portare"}, [S_G_SYS] = {"System", "Sistema"}, [S_G_SET] = {"Settings", "Impostazioni"}, [S_G_DAT] = {"Data", "Dati"},
    [S_I_SYS] = {"System", "Sistema"}, [S_I_SET] = {"Settings", "Impostazioni"},
    [S_SRCCAP] = {"Source: %s used of %s", "Origine: %s usati su %s"},
    [S_SELCAP] = {"Selected %s · free %s of %s", "Selezionato %s · liberi %s su %s"},
    [S_MISSING] = {"%s missing", "Mancano %s"},
    [S_NOSYS] = {"Without the system, the card must already have ZyperOS.", "Senza il sistema la scheda deve avere già ZyperOS."},
    [S_C1_T] = {"Copy to New Card", "Copia su nuova SD"},
    [S_C1_X] = {"Everything you chose (%s) will be copied from your current card to the new one. Your current card is not changed or erased.", "Tutto quello che hai scelto (%s) verrà copiato dalla scheda attuale su quella nuova. La scheda attuale non viene modificata né cancellata."},
    [S_C_GO] = {"Continue", "Continua"}, [S_C_GO2] = {"Erase and Start", "Cancella e inizia"},
    [S_C2_T] = {"Format the New Card", "Formatta la nuova SD"},
    [S_C2_X] = {"The new card (%s) will be formatted: everything on it now will be deleted. If you need it, cancel and save it first.", "La nuova scheda (%s) verrà formattata: tutto quello che c'è ora andrà perso. Se ti serve, annulla e salvalo prima."},
    [S_P_CLONE] = {"Cloning the System", "Clono il sistema"}, [S_P_COPY] = {"Copying the Data", "Copio i dati"}, [S_P_VERIFY] = {"Verifying the Data", "Verifico i dati"},
    [S_P_NOOFF] = {"Do not turn off the console", "Non spegnere la console"},
    [S_D_T] = {"Migration Complete", "Migrazione completata"},
    [S_D_X] = {"Turn off the console, put the new card in slot 1 and turn it on. The original card stays untouched as a backup.", "Spegni la console, metti la nuova scheda nello slot 1 e riaccendi. La scheda originale resta intatta come backup."},
    [S_E_T] = {"Migration Failed", "Migrazione non riuscita"},
    [S_E_X] = {"The card could not be written. The original card is untouched.", "Non è stato possibile scrivere la scheda. L'originale è intatta."},
    [S_X_SMALL] = {"This card is not bigger than the source.", "Questa scheda non è più grande dell'origine."},
    [S_X_NONE] = {"No card in slot 2.", "Nessuna scheda nello slot 2."}, [S_NOTREADY] = {"Not ready", "Non pronta"}, [S_X_BATT] = {"Battery too low: charge the console or plug it in.", "Batteria troppo scarica: carica la console o collegala."},
    [S_X_OTHER] = {"This card cannot be used for the migration.", "Questa scheda non si può usare per la migrazione."},
    [S_PART1] = {"1 partition", "1 partizione"}, [S_PARTN] = {"%d partitions", "%d partizioni"},
    [S_EMPTY] = {"empty", "vuota"}, [S_USED] = {"%s used", "%s usati"}, [S_CARD] = {"SD card", "Scheda SD"},
};
static int lang = 0;
#define L(id) (STR[id][lang])
static int lang_pref = 0;   /* 0 automatica (la lingua di ZyperOS), 1 italiano, 2 inglese: si cambia da Info e si ricorda in zmigrate.cfg */
static char appdir_cfg[PATH_MAX + 20];
static void set_lang(void) {
    const char *e = getenv("MIGRATE_LANG");
    if (!e || !*e) e = getenv("R36S_LANG");
    lang = e && !strncmp(e, "it", 2) ? 1 : 0;
    if (lang_pref == 1) lang = 1; else if (lang_pref == 2) lang = 0;
}

/* ---------- colori ---------- */
static int theme_mode = 0, sys_dark = 0;   /* 0 auto, 1 chiaro, 2 scuro, 3 Cartone */
static SDL_Color mixc(SDL_Color a, SDL_Color b, int pct) {   /* pct% di b su a */
    return RGB((a.r * (100 - pct) + b.r * pct) / 100, (a.g * (100 - pct) + b.g * pct) / 100, (a.b * (100 - pct) + b.b * pct) / 100);
}
static SDL_Color shiftc(SDL_Color c, const int d[3], float f) {
    int r = c.r + (int)(d[0] * f), g = c.g + (int)(d[1] * f), b = c.b + (int)(d[2] * f);
    return RGB(r < 0 ? 0 : r > 255 ? 255 : r, g < 0 ? 0 : g > 255 ? 255 : g, b < 0 ? 0 : b > 255 ? 255 : b);
}
static int eff_theme(void) {   /* 1 chiaro, 2 scuro, 3 Cartone */
    const char *e = getenv("MIGRATE_THEME");
    int m = e && *e ? atoi(e) : theme_mode;
    if (m == 0) return sys_dark ? 2 : 1;   /* Auto segue il sistema: chiaro nativo o scuro nativo (il Cartone solo se scelto) */
    return m;
}
static void apply_theme(void) {
    static const unsigned GL[3] = {0xe6e4da, 0xe3e3e1, 0xdde2e7}, GD[3] = {0x111310, 0x0e1526, 0x1e2120};
    int t = eff_theme();
    z_dark = t == 2;
    if (z_dark) {   /* Salt & Pepper */
        SDL_Color g0 = ZHEX(GD[0]), g = ZHEX(GD[tone]); int d[3] = {g.r - g0.r, g.g - g0.g, g.b - g0.b};
        Z_BG = g; Z_PANEL = shiftc(ZHEX(0x1d201e), d, 0.7f); Z_SOFT = ZHEX(0xc3c3ba); Z_TEXT = ZHEX(0xe4e2d8); Z_SUB = ZHEX(0x969998);
        Z_LINE = shiftc(ZHEX(0x3a3e3c), d, 1); Z_BADGE = shiftc(ZHEX(0x303433), d, 1); Z_OK = ZHEX(0xbef23c); Z_WARN = ZHEX(0xe0705a);
        Z_TRACK = shiftc(ZHEX(0x3f4341), d, 1); Z_INK = accent;
    } else if (t == 3) {   /* Cartone: la tavolozza dello store (chiaro, sfondo crema, toni di cartone; la selezione e' un misto carta/accent) */
        SDL_Color card = RGB(252, 249, 242);
        Z_BG = RGB(238, 229, 211); Z_PANEL = card; Z_LINE = RGB(190, 152, 104);
        Z_TEXT = RGB(52, 40, 30); Z_SUB = RGB(126, 106, 84); Z_SOFT = mixc(Z_TEXT, Z_SUB, 25);
        Z_BADGE = mixc(RGB(206, 168, 116), card, 50); Z_TRACK = mixc(RGB(206, 168, 116), card, 30);
        Z_OK = RGB(52, 128, 62); Z_WARN = RGB(176, 70, 38); Z_INK = RGB(176, 104, 24);   /* verde e ocra come nello store; rosso di cartone per l'avviso */
    } else {   /* Beard: il chiaro nativo di sistema, col tono scelto nel sistema */
        int tn = tone;
        SDL_Color g0 = ZHEX(GL[0]), g = ZHEX(GL[tn]); int d[3] = {g.r - g0.r, g.g - g0.g, g.b - g0.b};
        Z_BG = g; Z_PANEL = shiftc(ZHEX(0xf5f4ee), d, 0.7f); Z_SOFT = ZHEX(0x3d403e); Z_TEXT = ZHEX(0x1a1c1a); Z_SUB = ZHEX(0x5a5d5a);
        Z_LINE = shiftc(ZHEX(0xc9c7bc), d, 1); Z_BADGE = shiftc(ZHEX(0xd9d7cc), d, 1); Z_OK = ZHEX(0x476b00); Z_WARN = ZHEX(0xb23f28);
        Z_TRACK = shiftc(ZHEX(0xcfcdc2), d, 1); Z_INK = mixc(accent, RGB(0, 0, 0), 45);
    }
    Z_PILL = t == 3 ? mixc(RGB(252, 249, 242), accent, 45) : accent;   /* Cartone: selezione = mix carta/accent come nello store */
    if (t == 3) { Z_PILLT = Z_TEXT; return; }
    Z_PILLT = (accent.r * 299 + accent.g * 587 + accent.b * 114) / 1000 > 140 ? ZHEX(0x111310) : ZHEX(0xf5f4ee);
}

/* ---------- disegno di base ---------- */
static void set_color(SDL_Color c) { SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a); }
static void fill(int x, int y, int w, int h, SDL_Color c) { SDL_Rect r = {x, y, w, h}; SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE); set_color(c); SDL_RenderFillRect(ren, &r); }

#define TC_N 192
static struct TextCache { TTF_Font *f; SDL_Color c; char s[160]; SDL_Texture *t; int w, h; } tcache[TC_N];
static int tc_next = 0;
static int text_w(TTF_Font *f, const char *s) {
    for (int i = 0; i < TC_N; i++) if (tcache[i].t && tcache[i].f == f && !strcmp(tcache[i].s, s)) return tcache[i].w;
    int w = 0, h = 0;
    TTF_SizeUTF8(f, s, &w, &h);
    return w;
}
static int draw_text(TTF_Font *f, const char *s, int x, int y, SDL_Color c) {
    if (!s || !*s) return 0;
    struct TextCache *e = NULL;
    size_t len = strlen(s);
    if (len < sizeof tcache[0].s)
        for (int i = 0; i < TC_N; i++) {
            struct TextCache *k = &tcache[i];
            if (k->t && k->f == f && k->c.r == c.r && k->c.g == c.g && k->c.b == c.b && !strcmp(k->s, s)) { e = k; break; }
        }
    if (!e) {
        SDL_Surface *sf = TTF_RenderUTF8_Blended(f, s, c);
        if (!sf) return 0;
        SDL_Texture *t = SDL_CreateTextureFromSurface(ren, sf);
        int w = sf->w, h = sf->h;
        SDL_FreeSurface(sf);
        if (!t) return 0;
        if (len >= sizeof tcache[0].s) { SDL_Rect d = {x, y, w, h}; SDL_RenderCopy(ren, t, NULL, &d); SDL_DestroyTexture(t); return w; }
        e = &tcache[tc_next];
        tc_next = (tc_next + 1) % TC_N;
        if (e->t) SDL_DestroyTexture(e->t);
        e->f = f; e->c = c; e->t = t; e->w = w; e->h = h;
        snprintf(e->s, sizeof e->s, "%s", s);
    }
    SDL_Rect d = {x, y, e->w, e->h};
    SDL_RenderCopy(ren, e->t, NULL, &d);
    return e->w;
}
/* testo con il CENTRO verticale in cy; anchor: 0 sinistra, 1 centro, 2 destra */
static int ztext(TTF_Font *f, const char *s, int x, int cy, SDL_Color c, int anchor) {
    if (!s || !*s) return 0;
    int w = text_w(f, s);
    draw_text(f, s, anchor == 1 ? x - w / 2 : anchor == 2 ? x - w : x, cy - TTF_FontHeight(f) / 2, c);
    return w;
}
static void fit(TTF_Font *f, char *s, int maxw) {   /* accorcia da destra con "..." (senza spezzare un carattere UTF-8) */
    if (text_w(f, s) <= maxw) return;
    size_t n = strlen(s);
    while (n > 1) {
        n--;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
        char tmp[700];
        snprintf(tmp, sizeof tmp, "%.*s...", (int)n, s);
        if (text_w(f, tmp) <= maxw) { strcpy(s, tmp); return; }
    }
}
static void fit_left(TTF_Font *f, char *s, int maxw) {   /* accorcia da sinistra: "...Roms/Ports" */
    if (text_w(f, s) <= maxw) return;
    size_t n = strlen(s);
    char tmp[700];
    for (size_t i = 1; i < n; i++) {
        if (((unsigned char)s[i] & 0xC0) == 0x80) continue;
        snprintf(tmp, sizeof tmp, "...%s", s + i);
        if (text_w(f, tmp) <= maxw) { strcpy(s, tmp); return; }
    }
}
static int zwrap(TTF_Font *f, const char *src, int x, int y, int maxw, int maxl, int lh, SDL_Color c, int center) {   /* testo a capo; ritorna le righe */
    char buf[900], line[900] = "", word[260];
    snprintf(buf, sizeof buf, "%s", src);
    for (char *q = buf; *q; q++) if (*q == '\n' || *q == '\r') *q = ' ';
    int lines = 0;
    const char *p = buf;
    while (*p && lines < maxl) {
        int n = 0;
        while (*p == ' ') p++;
        while (*p && *p != ' ' && n < (int)sizeof word - 1) word[n++] = *p++;
        word[n] = 0;
        if (!n) break;
        char trial[1200];
        snprintf(trial, sizeof trial, "%s%s%s", line, *line ? " " : "", word);
        if (text_w(f, trial) > maxw && *line) {
            if (lines == maxl - 1) {
                char rest[1200];
                snprintf(rest, sizeof rest, "%s %s", line, p - n);
                fit(f, rest, maxw);
                ztext(f, rest, x, y + lines * lh + lh / 2, c, center ? 1 : 0);
                return maxl;
            }
            ztext(f, line, x, y + lines * lh + lh / 2, c, center ? 1 : 0);
            lines++;
            snprintf(line, sizeof line, "%s", word);
        } else snprintf(line, sizeof line, "%s", trial);
    }
    if (*line && lines < maxl) {
        char l2[900];
        snprintf(l2, sizeof l2, "%s", line);
        if (*p) { size_t l = strlen(l2); if (l > 3) strcpy(l2 + l - 3, "..."); }
        fit(f, l2, maxw);
        ztext(f, l2, x, y + lines * lh + lh / 2, c, center ? 1 : 0);
        lines++;
    }
    return lines;
}

/* rettangolo arrotondato con bordi morbidi, tenuto in una texture */
typedef struct { int w, h, rad, a; SDL_Color c; SDL_Texture *t; } ZRect;
static ZRect zrc[200];
static int nzrc = 0;
static void zrr(int x, int y, int w, int h, int rad, SDL_Color c, int a) {
    if (w < 1 || h < 1) return;
    if (square) rad = 0;
    if (rad > w / 2) rad = w / 2;
    if (rad > h / 2) rad = h / 2;
    if (rad <= 0) {
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, a);
        SDL_Rect r = {x, y, w, h};
        SDL_RenderFillRect(ren, &r);
        return;
    }
    SDL_Texture *t = NULL;
    for (int i = 0; i < nzrc && !t; i++)
        if (zrc[i].w == w && zrc[i].h == h && zrc[i].rad == rad && zrc[i].a == a && zrc[i].c.r == c.r && zrc[i].c.g == c.g && zrc[i].c.b == c.b) t = zrc[i].t;
    if (!t) {
        SDL_Surface *su = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
        if (!su) return;
        Uint32 *px = su->pixels;
        for (int yy = 0; yy < h; yy++)
            for (int xx = 0; xx < w; xx++) {
                float cx = xx < rad ? rad - xx - 0.5f : xx >= w - rad ? xx - (w - rad) + 0.5f : 0;
                float cy = yy < rad ? rad - yy - 0.5f : yy >= h - rad ? yy - (h - rad) + 0.5f : 0;
                float cov = (cx > 0 && cy > 0) ? rad - sqrtf(cx * cx + cy * cy) + 0.5f : 1;
                cov = cov < 0 ? 0 : cov > 1 ? 1 : cov;
                px[yy * (su->pitch / 4) + xx] = ((Uint32)(a * cov) << 24) | (c.r << 16) | (c.g << 8) | c.b;
            }
        t = SDL_CreateTextureFromSurface(ren, su);
        SDL_FreeSurface(su);
        if (!t) return;
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        if (nzrc == (int)(sizeof zrc / sizeof *zrc)) { for (int i = 0; i < nzrc; i++) SDL_DestroyTexture(zrc[i].t); nzrc = 0; }
        zrc[nzrc++] = (ZRect){w, h, rad, a, c, t};
    }
    SDL_Rect d = {x, y, w, h};
    SDL_RenderCopy(ren, t, NULL, &d);
}

/* legenda dei tasti: cerchietto con la lettera (pillola per Start), poi l'azione; il gruppo e' centrato */
static int leg_danger = 0, pop_danger = 0;   /* colore di pericolo nativo (warning) per legenda e titolo delle finestre */
static SDL_Color on_warn(void);
static void zlegend(int cy, const char *const *key, const char *const *lab, int n) {
    int total = 0;
    for (int i = 0; i < n; i++) total += (strlen(key[i]) > 1 ? (text_w(zf_tiny, key[i]) + 14 > 44 ? text_w(zf_tiny, key[i]) + 14 : 44) : 20) + 8 + text_w(zf_tiny, lab[i]) + (i < n - 1 ? 18 : 0);
    int x = W / 2 - total / 2;
    for (int i = 0; i < n; i++) {
        int kw = strlen(key[i]) > 1 ? (text_w(zf_tiny, key[i]) + 14 > 44 ? text_w(zf_tiny, key[i]) + 14 : 44) : 20;   /* glifo 32 u = 20 px; parola chrome 15 px text-soft */
        zrr(x, cy - 10, kw, 20, 10, leg_danger ? mixc(Z_BADGE, Z_WARN, 40) : Z_BADGE, 255);
        ztext(zf_tiny, key[i], x + kw / 2, cy, leg_danger ? Z_WARN : Z_SUB, 1);
        int w = ztext(zf_tiny, lab[i], x + kw + 8, cy, Z_SOFT, 0);
        x += kw + 8 + w + 18;
    }
}

static int zp_x, zp_w, zp_pad, zp_y0, zp_rule, zp_cy;
/* cornice di una pagina: 6 righe da 72 unita' come la Toolbox */
static void zpanel(const char *title, const char *right) {
    int pad = ZU(56), pw = ZU(976), px = (W - pw) / 2, py = ZU(96), rad = ZU(28), fr = ZU(3);
    int head_h = 34 + pad, co = head_h + pad / 2;
    int ph = co + ZROWS * ZROW_H + pad / 2;
    set_color(Z_BG);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
    SDL_RenderClear(ren);
    for (int k = 3; k >= 1; k--) zrr(px - k, py + 2 + k, pw + 2 * k, ph, rad + k, RGB(0, 0, 0), z_dark ? 20 : 7);
    zrr(px, py, pw, ph, rad, Z_LINE, 255);
    zrr(px + fr, py + fr, pw - 2 * fr, ph - 2 * fr, rad - fr, Z_PANEL, 255);
    int tw = right && *right ? text_w(zf_small, right) + 16 : 0;
    char t[300];
    snprintf(t, sizeof t, "%s", title);
    fit(zf_head, t, pw - 2 * pad - 2 * (tw > 110 ? tw : 110));
    int ty = py + (head_h - pad / 2) / 2 + 4;
    ztext(zf_head, t, px + pw / 2, ty, Z_SOFT, 1);
    if (right) ztext(zf_small, right, px + pw - pad, ty, Z_SUB, 2);
    fill(px + pad, py + head_h, pw - 2 * pad, 2, Z_LINE);
    zp_rule = py + co + ZROWS * ZROW_H;
    zp_x = px; zp_w = pw; zp_pad = pad; zp_y0 = py + co;
    zp_cy = 450;   /* centro della legenda: 720 u = 450 px, sotto il pannello */
}

/* sfondo scurito + riquadro (menu, domande, messaggi) */
static void zy_popup(const char *title, int w, int h, int y) {
    int x = (W - w) / 2, rad = ZU(28), fr = ZU(3);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, z_dark ? 120 : 71);
    SDL_Rect all = {0, 0, W, H};
    SDL_RenderFillRect(ren, &all);
    for (int k = 3; k >= 1; k--) zrr(x - k, y + 2 + k, w + 2 * k, h, rad + k, RGB(0, 0, 0), z_dark ? 30 : 12);
    zrr(x, y, w, h, rad, Z_LINE, 255);
    zrr(x + fr, y + fr, w - 2 * fr, h - 2 * fr, rad - fr, Z_PANEL, 255);
    if (title) {
        char t[96];
        snprintf(t, sizeof t, "%s", title);
        fit(zf_head, t, w - 80);
        ztext(zf_head, t, W / 2, y + 40, pop_danger ? Z_WARN : Z_SOFT, 1);
        fill(x + 36, y + 66, w - 72, 2, Z_LINE);
    }
}

static SDL_Color on_warn(void) { return (Z_WARN.r * 299 + Z_WARN.g * 587 + Z_WARN.b * 114) / 1000 > 140 ? ZHEX(0x111310) : ZHEX(0xf5f4ee); }

/* ---------- dati finti (la demo non legge nessuna scheda) ---------- */
#define MB (1048576LL)
#define GB (1073741824LL)
static MgModel model;
static MgCard card;
static int dst_mode = 0, batt = 82, dst_parts = 1;   /* dst_mode: 0 ok, 1 piu' piccola, 2 nessuna scheda, 3 appena piu' grande (stretta) */
static ll dst_used = 0;
static int real = 0, dry = 0;   /* real: lavora sulle schede davvero (il worker); dry: la prova che legge soltanto, senza scrivere. Senza real e' la demo con dati finti */
static int charging_now = 0, scanning = 0, powering = 0;
static char cmdline[512] = "", scan_name[96] = "", err_msg[200] = "", run_name[160] = "";
static int dst_has_sys = 0;   /* la scheda di destinazione ha gia' ZyperOS: solo allora il Sistema si puo' togliere (MIGRATE_DST_SYS=1 nella demo) */
static int sys_locked(int i) { return i >= 0 && model.it[i].group == MG_G_SYS && !dst_has_sys; }
static int roms_idx = -1, exp_data = 0, exp_roms = 0;   /* sezioni aperte sotto la riga (come un albero) */
#define VERIFY_ROW (-3)   /* l'interruttore "controllo completo dei file" in fondo alla lista */
static int verify_full = 1;
#define DATA_ROW (-2)   /* la riga "Dati" del livello 0 (non e' un elemento del modello: raccoglie tutti quelli del gruppo Dati) */

static void build_demo(void) {
    memset(&model, 0, sizeof model);
    mg_add(&model, "ZyperOS", MG_SYS_BYTES, MG_G_SYS, -1, 1);
    model.sys_files = 593 * MB;
    mg_add(&model, ".userdata", 159 * MB, MG_G_SET, -1, 1);
    roms_idx = mg_add(&model, "Roms", 0, MG_G_DAT, -1, 1);
    static const struct { const char *n; ll mb; } R[] = {{"Ports", 120}, {"GBA", 310}, {"GBC", 60}, {"NES", 45}, {"SNES", 160}, {"Mega Drive", 85}, {"PlayStation", 640}};
    for (unsigned i = 0; i < sizeof R / sizeof *R; i++) mg_add(&model, R[i].n, R[i].mb * MB, MG_G_DAT, roms_idx, 1);
    static const struct { const char *n; ll mb; } D[] = {{"Bios", 151}, {"Saves", 2}, {"Music", 39}, {"Menu Music", 45}, {"Videos", 5}, {"Cheats", 4}, {"Screenshots", 3}};
    for (unsigned i = 0; i < sizeof D / sizeof *D; i++) mg_add(&model, D[i].n, D[i].mb * MB, MG_G_DAT, -1, 1);
    const char *full = getenv("MIGRATE_FULL");   /* prova: la scheda e' quasi piena (n GB di dati), per vedere la barra stretta o rossa */
    if (full && atof(full) > 0) {
        double cur = 0, want = atof(full) * (double)GB;
        for (int i = 0; i < model.n; i++) if (model.it[i].group == MG_G_DAT) cur += (double)model.it[i].bytes;
        for (int i = 0; i < model.n; i++) if (model.it[i].group == MG_G_DAT) model.it[i].bytes = (ll)((double)model.it[i].bytes * want / cur);
    }
    ll used = model.sys_files;
    for (int i = 0; i < model.n; i++) used += model.it[i].bytes;
    card.src_bytes = 104857600LL * MG_SECTOR; card.src_used = used;
    { const char *hs = getenv("MIGRATE_DST_SYS"); dst_has_sys = hs && atoi(hs) > 0; }
    const char *d = getenv("MIGRATE_DEST");
    ll sec = 245452800LL;
    if (d && !strcmp(d, "small")) { dst_mode = 1; sec = 83886080LL; }
    else if (d && !strcmp(d, "none")) { dst_mode = 2; sec = 0; }
    else if (d && !strcmp(d, "tight")) { dst_mode = 3; sec = 107700000LL; dst_parts = 3; dst_used = 1200 * MB; }
    card.dst_bytes = sec * MG_SECTOR; card.dst_data_free = 0; card.dst_ready = 0;
}
static ll dst_sectors(void) { return card.dst_bytes / MG_SECTOR; }
static int dst_check(void) {
    MgCheck c = {MG_DST_DEV, real ? cmdline : "root=/dev/mmcblk0p2 rootfstype=squashfs ro", real ? card.src_bytes / MG_SECTOR : 104857600LL, dst_sectors(), 0, 1, real ? dst_has_sys : 0, batt, real ? charging_now : 0};
    c.need_bytes = 0;   /* la pagina della scheda controlla la scheda; se la selezione ci sta lo dice poi la barra */
    c.with_sys = 1;
    if (dst_mode == 2) c.dst_dev = "";
    return mg_check(&c);
}
static void sz(ll b, char *o, size_t n) { mg_fmt_size(b, lang == 1, o, n); }

/* ---------- elementi grafici ---------- */
static SDL_Color segcol(int g) { return g == 0 ? Z_INK : g == 1 ? mixc(Z_INK, Z_PANEL, 22) : mixc(Z_INK, Z_PANEL, 40); }
static void draw_check(int cx, int cy, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, 255);
    for (int o = -1; o <= 0; o++) {
        SDL_RenderDrawLine(ren, cx - 4, cy + o, cx - 1, cy + 3 + o);
        SDL_RenderDrawLine(ren, cx - 1, cy + 3 + o, cx + 4, cy - 3 + o);
    }
}
static void draw_circle_state(int x, int cy, int st, int foc) {   /* 0 vuoto, 1 in parte, 2 scelto */
    SDL_Color on = foc ? Z_PILLT : Z_PILL, ring = foc ? Z_PILLT : Z_LINE, hole = foc ? Z_PILL : Z_PANEL, mark = foc ? Z_PILL : Z_PILLT;
    if (st == 0) { zrr(x, cy - 9, 18, 18, 9, ring, 255); zrr(x + 2, cy - 7, 14, 14, 7, hole, 255); return; }
    zrr(x, cy - 9, 18, 18, 9, on, 255);
    if (st == 2) draw_check(x + 9, cy, mark);
    else fill(x + 5, cy - 1, 8, 2, mark);
}
/* barra della scheda: segmenti Sistema / Impostazioni / Dati / (rosso: quello che non ci sta), a pezzi sovrapposti dal piu' lungo al
 * piu' corto. Con "fl" e' l'avanzamento: i segmenti stanno sbiaditi e si riempiono nell'ordine. */
static void draw_bar(int x, int y, int w, int h, const MgBar *b, const MgFill *fl, SDL_Color gap) {
    int rad = h / 2;
    zrr(x, y, w, h, rad, Z_TRACK, 255);
    if (b->total <= 0) return;
    float e[4], bnd[4];
    bnd[0] = b->f_sys; bnd[1] = bnd[0] + b->f_set; bnd[2] = bnd[1] + b->f_dat; bnd[3] = bnd[2] + b->f_red;
    SDL_Color col[4] = {segcol(0), segcol(1), segcol(2), Z_WARN};
    for (int pass = 0; pass < (fl ? 2 : 1); pass++) {
        if (fl && pass == 0) for (int i = 0; i < 4; i++) e[i] = bnd[i];
        else if (fl) { e[0] = b->f_sys * fl->sys; e[1] = e[0] + b->f_set * fl->set; e[2] = e[1] + b->f_dat * fl->dat; e[3] = e[2]; }
        else for (int i = 0; i < 4; i++) e[i] = bnd[i];
        for (int i = 3; i >= 0; i--) {
            if (e[i] <= 0.0005f || (i == 3 && b->f_red <= 0) || (fl && pass == 1 && i == 3)) continue;
            int ww = (int)(w * e[i] + 0.5f);
            if (ww < 1) continue;
            SDL_Color c = fl && pass == 0 ? mixc(col[i], Z_TRACK, 88) : col[i];
            zrr(x, y, ww, h, rad, c, 255);
        }
    }
    for (int i = 0; i < 3; i++)   /* una fessura fra un gruppo e il successivo */
        if (bnd[i] > 0.004f && bnd[i] < 0.996f && bnd[i + 1] > bnd[i]) fill(x + (int)(w * bnd[i]) - 1, y, 2, h, gap);
}

/* ---------- lista di selezione ---------- */
typedef struct { int kind, idx, y, h, ind; } Row;   /* ind: rientro (0 Sistema/Impostazioni/Dati, 1 dentro Dati, 2 dentro Roms) */   /* kind 0 intestazione di gruppo, 1 elemento */
static Row rows[200];
static int nrows = 0, cur = 0, scr_t = 0, total_h = 0;
static Glide g_scr, g_pill;
static int anim_moving = 0;
#define AREA (4 * ZROW_H)
#define HDR_H 26

static void add_row(int idx, int ind) { rows[nrows++] = (Row){1, idx, total_h, ZROW_H, ind}; total_h += ZROW_H; }
static void build_rows(void) {
    nrows = 0; total_h = 0;
    for (int g = 0; g < 2; g++)
        for (int i = 0; i < model.n; i++) if (model.it[i].group == g && model.it[i].parent < 0) add_row(i, 0);
    add_row(DATA_ROW, 0);
    if (exp_data)   /* Dati aperto: le sue cartelle sotto, rientrate; Roms a sua volta si apre sui sistemi */
        for (int i = 0; i < model.n; i++) if (model.it[i].group == MG_G_DAT && model.it[i].parent < 0) {
            add_row(i, 1);
            if (i == roms_idx && exp_roms) for (int k = 0; k < model.n; k++) if (model.it[k].parent == roms_idx) add_row(k, 2);
        }
    add_row(VERIFY_ROW, 0);
    if (cur >= nrows) cur = nrows - 1;
    if (cur < 0) cur = 0;
}
static void keep_cursor_on(int idx) { for (int r = 0; r < nrows; r++) if (rows[r].idx == idx) { cur = r; return; } }
static void clampview(void) {
    int top = rows[cur].y, bot = rows[cur].y + rows[cur].h;
    if (cur > 0 && rows[cur - 1].kind == 0) top = rows[cur - 1].y;
    if (top < scr_t) scr_t = top;
    else if (bot > scr_t + AREA) scr_t = bot - AREA;
    int mx = total_h > AREA ? total_h - AREA : 0;
    if (scr_t > mx) scr_t = mx;
    if (scr_t < 0) scr_t = 0;
}
static void move_cur(int d) {
    int n = cur;
    do { n += d; } while (n >= 0 && n < nrows && rows[n].kind == 0);
    if (n < 0 || n >= nrows) return;
    cur = n; clampview();
}
static int data_state(void) {   /* 0 niente, 1 in parte, 2 tutto: su tutti gli elementi del gruppo Dati */
    int on = 0, all = 0;
    for (int i = 0; i < model.n; i++) if (model.it[i].group == MG_G_DAT) { all++; if (model.it[i].sel) on++; }
    return on == 0 ? 0 : on == all ? 2 : 1;
}
static void data_toggle(void) { int to = data_state() != 2; for (int i = 0; i < model.n; i++) if (model.it[i].group == MG_G_DAT) model.it[i].sel = to; }
static ll data_total(void) { ll t = 0; for (int i = 0; i < model.n; i++) if (model.it[i].group == MG_G_DAT) t += model.it[i].bytes; return t; }
static int row_is_folder(int i) { return i == DATA_ROW || (i >= 0 && model.it[i].group == MG_G_DAT && model.it[i].parent < 0 && mg_nchildren(&model, i) > 0); }
static int row_expanded(int i) { return i == DATA_ROW ? exp_data : i == roms_idx ? exp_roms : 0; }
static int row_parent(int i) { return i == DATA_ROW || i < 0 ? -1 : model.it[i].parent >= 0 ? model.it[i].parent : model.it[i].group == MG_G_DAT ? DATA_ROW : -1; }
static const char *item_name(int i) {
    if (i == DATA_ROW) return L(S_G_DAT);
    if (i == VERIFY_ROW) return L(S_VFULL);
 return i == 0 && model.it[i].group == MG_G_SYS ? L(S_I_SYS) : i == 1 && model.it[i].group == MG_G_SET ? L(S_I_SET) : model.it[i].name; }
static ll item_show_bytes(int i) {   /* quello che si vede accanto al nome: per il Sistema, tutto l'OS (1,1 GB + la cartella ZyperOS) */
    if (model.it[i].group == MG_G_SYS) return MG_SYS_BYTES + model.sys_files;
    return mg_item_total(&model, i);
}
static void draw_chevron(int x, int cy, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, 255);
    for (int o = 0; o < 2; o++) { SDL_RenderDrawLine(ren, x, cy - 5 + o, x + 4, cy + o); SDL_RenderDrawLine(ren, x + 4, cy + o, x, cy + 5 + o); }
}
static void draw_chevron_down(int cx, int cy, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, 255);
    for (int o = 0; o < 2; o++) { SDL_RenderDrawLine(ren, cx - 5, cy - 2 + o, cx, cy + 3 + o); SDL_RenderDrawLine(ren, cx, cy + 3 + o, cx + 5, cy - 2 + o); }
}
static void draw_item(int y, const Row *r, int foc) {
    int cy = y + ZROW_H / 2, x = zp_x + zp_pad, right = zp_x + zp_w - zp_pad, i = r->idx;
    if (r->kind == 0) {
        int g = i;
        zrr(x, y + HDR_H / 2 - 5, 10, 10, 3, segcol(g), 255);
        ztext(zf_small, L(g == 0 ? S_G_SYS : g == 1 ? S_G_SET : S_G_DAT), x + 18, y + HDR_H / 2, Z_SUB, 0);
        return;
    }
    int st = i == VERIFY_ROW ? (verify_full ? 2 : 0) : i == DATA_ROW ? data_state() : mg_state(&model, i), folder = row_is_folder(i);
    int lk = sys_locked(i);   /* Sistema obbligatorio: grigio e sempre scelto */
    SDL_Color tc = lk ? (foc ? mixc(Z_PILL, Z_PILLT, 55) : Z_SUB) : foc ? Z_PILLT : Z_SOFT, vc = foc ? mixc(Z_PILL, Z_PILLT, 72) : Z_SUB;
    x += r->ind * 26;
    if (lk) { zrr(x, cy - 9, 18, 18, 9, foc ? mixc(Z_PILL, Z_PILLT, 55) : Z_LINE, 255); draw_check(x + 9, cy, foc ? Z_PILL : Z_PANEL); }
    else draw_circle_state(x, cy, st, foc);
    int nx = x + 30;
    if (r->ind == 0 && i != VERIFY_ROW) { zrr(x + 30, cy - 5, 10, 10, 3, foc ? Z_PILLT : segcol(i == DATA_ROW ? MG_G_DAT : model.it[i].group), 255); nx = x + 48; }   /* il colore del segmento nella barra */
    char val[48];
    if (i == VERIFY_ROW) {
        const char *vs = verify_full ? L(S_VSLOW) : "";
        int vw0 = vs[0] ? ztext(zf_meta, vs, right, cy, vc, 2) : 0;
        char nm0[160]; snprintf(nm0, sizeof nm0, "%s", item_name(i)); fit(zf_row, nm0, right - vw0 - 16 - nx);
        ztext(zf_row, nm0, nx, cy, tc, 0);
        return;
    }
    ll shown = i == DATA_ROW ? (st == 1 ? mg_group_bytes(&model, MG_G_DAT) : data_total()) : folder && st == 1 ? mg_item_bytes(&model, i) : item_show_bytes(i);
    sz(shown, val, sizeof val);
    int rx = right;
    if (folder) { if (row_expanded(i)) draw_chevron_down(right - 3, cy, vc); else draw_chevron(right - 5, cy, vc); rx = right - 16; }
    int vw = ztext(zf_meta, val, rx, cy, vc, 2);
    char nm[160];
    snprintf(nm, sizeof nm, "%s", item_name(i));
    fit(zf_row, nm, rx - vw - 16 - nx);
    ztext(zf_row, nm, nx, cy, tc, 0);
}
static void draw_list(void) {
    Uint32 now = SDL_GetTicks();
    float vv = gl_to(&g_scr, (float)scr_t, now, AN_QUICK_MS);
    float py = gl_to(&g_pill, (float)rows[cur].y, now, AN_QUICK_MS);
    if (gl_active(&g_scr) || gl_active(&g_pill)) anim_moving = 1;
    SDL_Rect clip = {zp_x + 3, zp_y0, zp_w - 6, AREA};
    SDL_RenderSetClipRect(ren, &clip);
    zrr(zp_x + zp_pad / 2, zp_y0 + (int)(py - vv + 0.5f), zp_w - zp_pad, ZROW_H, ZU(14), Z_PILL, 255);
    for (int k = 0; k < nrows; k++) {
        int y = zp_y0 + (int)(rows[k].y - vv + 0.5f);
        if (y + rows[k].h < zp_y0 || y > zp_y0 + AREA) continue;
        draw_item(y, &rows[k], k == cur);
    }
    SDL_RenderSetClipRect(ren, NULL);
    if (total_h > AREA) {   /* barra di scorrimento sul bordo destro */
        int bx = zp_x + zp_w - 14, bh = AREA - 8, th = bh * AREA / total_h;
        if (th < 16) th = 16;
        int ty = zp_y0 + 4 + (int)((bh - th) * (vv / (float)(total_h - AREA)) + 0.5f);
        zrr(bx, zp_y0 + 4, 4, bh, 2, Z_LINE, 255);
        zrr(bx, ty, 4, th, 2, Z_SUB, 255);
    }
}

/* ---------- barra della scheda con i testi ---------- */
static int bar_bits(MgBar *b) { mg_bar(&model, &card, b); return mg_can_next(&model, b); }
static void draw_card_block(void) {
    int x = zp_x + zp_pad, w = zp_w - 2 * zp_pad, base = zp_y0 + AREA + 4;
    fill(zp_x + zp_pad, zp_y0 + AREA + 1, zp_w - 2 * zp_pad, 2, Z_LINE);
    char a[24], b2[24], cap[160];
    sz(card.src_used, a, sizeof a); sz(card.src_bytes, b2, sizeof b2);
    snprintf(cap, sizeof cap, L(S_SRCCAP), a, b2);
    ztext(zf_tiny, cap, x, base + 10, Z_SUB, 0);
    zrr(x, base + 19, w, 5, 2, Z_TRACK, 255);
    int uw = (int)(w * (double)card.src_used / (double)(card.src_bytes > 0 ? card.src_bytes : 1));
    if (uw > w) uw = w;
    if (uw > 0) zrr(x, base + 19, uw < 5 ? 5 : uw, 5, 2, Z_SUB, 255);
    MgBar b;
    bar_bits(&b);
    draw_bar(x, base + 34, w, 16, &b, NULL, Z_PANEL);
    char s1[24], s2[24], s3[24], line[200];
    if (b.total <= 0) { ztext(zf_small, L(S_NOSYS), W / 2, base + 66, Z_WARN, 1); return; }
    if (b.missing) { sz(b.missing, s1, sizeof s1); snprintf(line, sizeof line, L(S_MISSING), s1); ztext(zf_small, line, W / 2, base + 66, Z_WARN, 1); return; }
    sz(b.sys + b.set + b.dat, s1, sizeof s1); sz(b.free_b, s2, sizeof s2); sz(b.total, s3, sizeof s3);
    snprintf(line, sizeof line, L(S_SELCAP), s1, s2, s3);
    ztext(zf_small, line, W / 2, base + 66, Z_SOFT, 1);
}

/* ---------- schermate ---------- */
enum { M_DEST, M_SEL, M_C1, M_C2, M_PROG, M_DONE, M_ERR, M_INTRO, M_ABOUT };
static char version[24] = "1.0.0";
static int mode = M_INTRO, running = 1;
static int cf_sel = 0;   /* 0 Annulla, 1 conferma (si parte sempre da Annulla) */
static float prog_pff = -1;   /* avanzamento reale della fase 0..1 (negativo = demo/anteprima: vale prog_pf) */
static ll run_clone = 0, run_copy = 0, run_over = 0, run_all = 0, run_ver = 0, ver_done = 0;   /* byte: clone, copia, fatti in tutto, da fare in tutto */
static double speed_bps = 0;
static int prog_phase = 0, prog_pf = 0, prog_demo = 0;   /* pf in percento della fase */
static Uint32 prog_t0 = 0;

static void row_pair(int i, const char *lab, const char *val, SDL_Color vc) {
    int cy = zp_y0 + i * ZROW_H + ZROW_H / 2, x = zp_x + zp_pad, right = zp_x + zp_w - zp_pad;
    char v[200];
    snprintf(v, sizeof v, "%s", val);
    int lw = text_w(zf_row, lab);
    fit(zf_meta, v, right - x - lw - 24);
    ztext(zf_row, lab, x, cy, Z_SOFT, 0);
    ztext(zf_meta, v, right, cy, vc, 2);
    if (i < 3) fill(zp_x + zp_pad, zp_y0 + (i + 1) * ZROW_H - 1, zp_w - 2 * zp_pad, 1, Z_LINE);
}
static void tri(int x1, int y1, int x2, int y2, int x3, int y3, SDL_Color c) {
    SDL_Vertex v[3] = {{{(float)x1, (float)y1}, {c.r, c.g, c.b, 255}, {0, 0}}, {{(float)x2, (float)y2}, {c.r, c.g, c.b, 255}, {0, 0}}, {{(float)x3, (float)y3}, {c.r, c.g, c.b, 255}, {0, 0}}};
    SDL_RenderGeometry(ren, NULL, v, 3, NULL, 0);
}
static void quad(int x1, int y1, int x2, int y2, int x3, int y3, int x4, int y4, SDL_Color c) { tri(x1, y1, x2, y2, x3, y3, c); tri(x1, y1, x3, y3, x4, y4, c); }
static void draw_sd(int x, int y, int w, int h, SDL_Color body, SDL_Color ink, const char *label) {   /* la micro SD vera di Stefano (vista dal retro): parte alta piena con un piccolo incavo a destra, poi un gradino e la parte dei contatti piu' stretta */
    zrr(x, y, w, h, 9, body, 255);
    int wn = w * 87 / 100, ya = y + h * 60 / 100, yb = y + h * 69 / 100;
    tri(x + w + 1, ya, x + wn, yb, x + w + 1, yb, Z_BG);                   /* il gradino inclinato */
    fill(x + wn, yb, w - wn + 2, y + h - yb + 2, Z_BG);                    /* la parte stretta sotto */
    {   /* il piccolo incavo sul lato destro: si allarga a 45 gradi verso il bordo (trapezio), non e' quadrato */
        int d = 8, by1 = y + h * 36 / 100, by2 = by1 + 22, xr = x + w;
        tri(xr + 1, by1, xr - d, by1 + d, xr - d, by2 - d, Z_BG);
        tri(xr + 1, by1, xr - d, by2 - d, xr + 1, by2, Z_BG);
        tri(xr + 1, by2, xr - d, by2 - d, xr + 1, by2 + 1, Z_BG);
    }
    SDL_Color cn = mixc(body, ink, 28);
    int span = wn - 12, gap = 3, pw = (span - 7 * gap) / 8;                /* gli 8 contatti, da un bordo all'altro della parte stretta */
    int used = 8 * pw + 7 * gap, x0 = x + 6 + (span - used) / 2;
    for (int i = 0; i < 8; i++) fill(x0 + i * (pw + gap), y + h - 36, pw, 36, cn);   /* i contatti arrivano fino al bordo in basso */
    ztext(zf_small, label, x + (w - w * 6 / 100) / 2, y + h * 30 / 100, ink, 1);
}
static void draw_intro(void) {
    set_color(Z_BG); SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE); SDL_RenderClear(ren);
    ztext(zf_head, L(S_TITLE), W / 2, ZU(66), Z_TEXT, 1);
    int cw = 112, ch = 149, cy0 = 106, lx = 124, rx = W - 124 - cw;
    draw_sd(lx, cy0, cw, ch, Z_PANEL, Z_TEXT, "ZyperOS");
    zrr(lx, cy0, cw, ch, 10, Z_PANEL, 0);
    draw_sd(rx, cy0, cw, ch, Z_PILL, Z_PILLT, L(S_NEWC));
    int ay = cy0 + ch / 2, ax0 = lx + cw + 26, ax1 = rx - 26;   /* la freccia dalla vecchia alla nuova */
    fill(ax0, ay - 2, ax1 - ax0 - 8, 5, Z_SUB);
    tri(ax1, ay, ax1 - 20, ay - 13, ax1 - 20, ay + 13, Z_SUB);
    zwrap(zf_meta, L(S_INTRO), W / 2, 300, 500, 3, 28, Z_TEXT, 1);
    zwrap(zf_small, L(S_INTRO2), W / 2, 392, 500, 2, 24, Z_SUB, 1);
    char vs[40]; snprintf(vs, sizeof vs, "v%s", version);
    ztext(zf_tiny, vs, W - ZU(30), 450, Z_SOFT, 2);
    const char *k[3] = {"A", "X", "B"}, *l[3] = {L(S_K_NEXT), L(S_ABOUT), L(S_K_EXIT)};
    zlegend(450, k, l, 3);
}
static void lang_load(void) {
    snprintf(appdir_cfg, sizeof appdir_cfg, "%s/zmigrate.cfg", appdir);
    FILE *f = fopen(appdir_cfg, "r"); char l[64];
    if (!f) return;
    while (fgets(l, sizeof l, f)) if (!strncmp(l, "lang=", 5)) lang_pref = !strncmp(l + 5, "it", 2) ? 1 : !strncmp(l + 5, "en", 2) ? 2 : 0;
    fclose(f);
}
static void lang_cycle(void) {
    lang_pref = (lang_pref + 1) % 3; set_lang();
    FILE *f = fopen(appdir_cfg, "w");
    if (f) { fprintf(f, "lang=%s\n", lang_pref == 1 ? "it" : lang_pref == 2 ? "en" : "auto"); fclose(f); }
}
static void draw_about(void) {
    set_color(Z_BG); SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE); SDL_RenderClear(ren);
    ztext(zf_head, L(S_ABOUT), W / 2, ZU(66), Z_TEXT, 1);
    ztext(zf_title, L(S_TITLE), W / 2, 132, Z_TEXT, 1);
    char vs[40]; snprintf(vs, sizeof vs, "v%s", version);
    ztext(zf_row, vs, W / 2, 170, Z_SUB, 1);
    ztext(zf_row, L(S_AB_BY), W / 2, 204, Z_TEXT, 1);
    zwrap(zf_meta, L(S_AB_TXT), W / 2, 252, 500, 3, 28, Z_SUB, 1);
    ztext(zf_tiny, L(S_AB_SRC), W / 2, 358, Z_SOFT, 1);
    char lg[80]; snprintf(lg, sizeof lg, "%s: %s", L(S_LANG), lang_pref == 0 ? L(S_AUTO) : lang_pref == 1 ? "Italiano" : "English");
    ztext(zf_meta, lg, W / 2, 402, Z_TEXT, 1);
    const char *k[2] = {"Y", "B"}, *l[2] = {L(S_LANG), L(S_K_BACK)};
    zlegend(450, k, l, 2);
}
static void draw_dest(void) {
    zpanel(L(S_TITLE), NULL);
    if (real && scanning) {   /* lettura delle schede in corso */
        ztext(zf_row, L(S_READING), W / 2, zp_y0 + 2 * ZROW_H, Z_SOFT, 1);
        char t[120]; snprintf(t, sizeof t, "%s", scan_name); fit(zf_tiny, t, 460);
        ztext(zf_tiny, t, W / 2, zp_y0 + 2 * ZROW_H + 34, Z_SUB, 1);
        const char *kb[1] = {"B"}, *lb[1] = {L(S_K_BACK)};
        zlegend(zp_cy, kb, lb, 1);
        return;
    }
    char a[24], b2[24], v[200], c[24];
    sz(card.src_bytes, a, sizeof a); sz(card.src_used, b2, sizeof b2);
    snprintf(v, sizeof v, "%s · ", a); { char u[64]; snprintf(u, sizeof u, L(S_USED), b2); strncat(v, u, sizeof v - strlen(v) - 1); }
    row_pair(0, L(S_SRC), v, Z_SUB);
    int rc = dst_check();
    if (dst_mode == 2) { row_pair(1, L(S_DST), "-", Z_SUB); row_pair(2, L(S_CONTENT), "-", Z_SUB); }
    else {
        sz(card.dst_bytes, a, sizeof a);
        row_pair(1, L(S_DST), a, Z_SUB);
        if (dst_parts == 1) snprintf(v, sizeof v, "%s · %s", L(S_PART1), L(S_EMPTY));
        else { char p[48]; snprintf(p, sizeof p, L(S_PARTN), dst_parts); sz(dst_used, c, sizeof c); snprintf(v, sizeof v, "%s · %s", p, c); }
        row_pair(2, L(S_CONTENT), v, Z_SUB);
    }
    if (rc == MG_OK) {
        row_pair(3, L(S_CHECKS), L(S_OK_BIGGER), Z_OK);
        char bt[32]; snprintf(bt, sizeof bt, L(S_BATT), batt); snprintf(v, sizeof v, "%s · %s", L(S_OK_UNMOUNTED), bt);
        ztext(zf_tiny, v, W / 2, zp_y0 + 4 * ZROW_H + 4, Z_SUB, 1);
    }
    else { row_pair(3, L(S_CHECKS), L(S_NOTREADY), Z_WARN); zwrap(zf_meta, rc == MG_E_NODEV ? L(S_X_NONE) : rc == MG_E_NOTBIGGER ? L(S_X_SMALL) : rc == MG_E_BATTERY ? L(S_X_BATT) : L(S_X_OTHER), W / 2, zp_y0 + 4 * ZROW_H + 22, 520, 2, 26, Z_WARN, 1); }
    if (rc == MG_OK) zwrap(zf_meta, L(S_WIPE), W / 2, zp_y0 + 4 * ZROW_H + 22, 520, 2, 26, Z_WARN, 1);
    const char *k[2] = {"A", "B"}, *l[2] = {L(S_K_NEXT), L(S_K_BACK)};
    if (rc == MG_OK) zlegend(zp_cy, k, l, 2);
    else if (real) { const char *k3[2] = {"A", "B"}, *l3[2] = {L(S_K_RETRY), L(S_K_BACK)}; zlegend(zp_cy, k3, l3, 2); }
    else zlegend(zp_cy, k + 1, l + 1, 1);
}
static void draw_sel(void) {
    zpanel(L(S_PICK), NULL);
    draw_list();
    draw_card_block();
    MgBar b;
    int ok = bar_bits(&b);
    int fold = row_is_folder(rows[cur].idx);
    const char *k[4] = {"Y", ">", "A", "B"}, *l[4] = {L(S_K_SELECT), L(row_expanded(rows[cur].idx) ? S_K_FOLD : S_K_OPEN), L(S_K_NEXT), L(S_K_BACK)};
    const char *kk[4], *ll_[4];
    int n = 0;
    for (int j = 0; j < 4; j++) { if (j == 0 && sys_locked(rows[cur].idx)) continue; if (j == 1 && !fold) continue; if (j == 2 && !ok) continue; kk[n] = k[j]; ll_[n++] = l[j]; }
    zlegend(zp_cy, kk, ll_, n);
}
static char cf_title[96], cf_text[300], cf_word[48];
static int cf_danger = 1;
#define HOLD_MS 1300   /* A tenuto per confermare */
static Uint32 hold_t0 = 0, hint_until = 0;   /* quando e' iniziata la pressione; fino a quando mostrare "Tieni A" dopo un tocco breve */
static float hold_force = -1;   /* solo per le anteprime */
static float rel_f = 0; static Uint32 rel_t0 = 0;   /* il livello al rilascio e quando: poi scende, piu' veloce di come sale */
#define DRAIN_X 2.6f
static float hold_pf(void) {
    if (hold_force >= 0) return hold_force;
    if (!hold_t0) {
        if (!rel_t0) return 0;
        float f = rel_f - (SDL_GetTicks() - rel_t0) * DRAIN_X / (float)HOLD_MS;
        if (f <= 0) { rel_t0 = 0; return 0; }
        return f;
    }
    float f = (SDL_GetTicks() - hold_t0) / (float)HOLD_MS; return f > 1 ? 1 : f;
}
static void draw_confirm(void) {
    int h = 284, y = (H - h) / 2, x = (W - 480) / 2 + 26, bw = (480 - 52 - 14) / 2, bh = 42, by = y + h - bh - 26;
    pop_danger = cf_danger;
    zy_popup(cf_title, 480, h, y);
    pop_danger = 0;
    zwrap(zf_meta, cf_text, W / 2, y + 78, 410, 4, 28, Z_SUB, 1);
    const char *w[2] = {L(S_K_CANCEL), cf_word};
    for (int i = 0; i < 2; i++) {
        int bx = x + i * (bw + 14), foc = cf_sel == i, dng = cf_danger && i == 1;
        float hf = i == 1 ? hold_pf() : 0;
        int hint = i == 1 && foc && (hf > 0 || SDL_GetTicks() < hint_until || hold_force >= 0);
        zrr(bx, by, bw, bh, ZU(28), dng && foc ? mixc(Z_WARN, Z_BG, 45) : foc ? Z_PILL : Z_BADGE, 255);   /* "Tieni A": il pulsante e' piu' scuro e la pillola si riempie */
        if (hint && hf > 0) {
            int fw = (int)(bw * hf); if (fw < ZU(28)) fw = ZU(28);
            SDL_Rect clip = {bx, by, fw, bh}; SDL_RenderSetClipRect(ren, &clip);
            zrr(bx, by, bw, bh, ZU(28), Z_WARN, 255);
            SDL_RenderSetClipRect(ren, NULL);
        }
        SDL_Color tc = dng && foc ? on_warn() : foc ? Z_PILLT : dng ? Z_WARN : Z_SOFT;
        if (hint) tc = hf > 0.55f ? on_warn() : Z_WARN;
        int tw = text_w(zf_meta, w[i]), gx = bx + (bw - tw - (i == 0 ? 28 : 0)) / 2;
        if (i == 0) { zrr(gx, by + bh / 2 - 10, 20, 20, 10, foc ? mixc(Z_PILL, Z_PILLT, 25) : Z_PANEL, 255); ztext(zf_tiny, "B", gx + 10, by + bh / 2, foc ? Z_PILLT : Z_SUB, 1); gx += 28; }
        if (i == 1 && hint) {   /* A (pallino) + "Tieni A" */
            const char *hw = L(S_HOLD); int hwid = text_w(zf_meta, hw);
            int fx2 = bx + (int)(bw * hf);   /* sul riempimento il testo e' chiaro, sul resto rosso: si legge sempre */
            SDL_Rect a1 = {bx, by, fx2 - bx, bh}, a2 = {fx2, by, bx + bw - fx2, bh};
            SDL_RenderSetClipRect(ren, &a1); ztext(zf_meta, hw, bx + (bw - hwid) / 2, by + bh / 2, on_warn(), 0);
            SDL_RenderSetClipRect(ren, &a2); ztext(zf_meta, hw, bx + (bw - hwid) / 2, by + bh / 2, Z_WARN, 0);
            SDL_RenderSetClipRect(ren, NULL);
        } else ztext(zf_meta, w[i], gx, by + bh / 2, tc, 0);
    }
}
static void sel_names(int n, char *o, size_t cap) {   /* l'n-esimo elemento scelto (per la scritta "sto copiando...") */
    int c = 0;
    o[0] = 0;
    for (int i = 0; i < model.n; i++) {
        if (model.it[i].group == MG_G_SYS) continue;
        int nc = mg_nchildren(&model, i);
        if (nc) { for (int k = 0; k < model.n; k++) if (model.it[k].parent == i && model.it[k].sel) { if (c++ == n) { snprintf(o, cap, "%s/%s", model.it[i].name, model.it[k].name); return; } } }
        else if (model.it[i].sel) { if (c++ == n) { snprintf(o, cap, "%s", item_name(i)); return; } }
    }
    if (n > 0) sel_names(0, o, cap);
}
static int sel_count(void) {
    int c = 0;
    for (int i = 0; i < model.n; i++) {
        if (model.it[i].group == MG_G_SYS) continue;
        int nc = mg_nchildren(&model, i);
        if (nc) { for (int k = 0; k < model.n; k++) if (model.it[k].parent == i && model.it[k].sel) c++; }
        else if (model.it[i].sel) c++;
    }
    return c;
}
static void draw_prog(void) {
    MgBar b; bar_bits(&b);
    float pf = prog_pff >= 0 ? prog_pff : prog_pf / 100.0f;
    MgFill fl;
    mg_fill(prog_phase, pf, b.sys, b.set, b.dat, &fl);
    int pct = mg_overall(prog_phase, pf, b.sys, b.set, b.dat);
    /* la parte vera ha due tappe, ognuna con la sua barra da 0 a 100%: 1) clone e copia, 2) verifica dei dati (la barra riparte da zero) */
    int stage2 = real && prog_phase == MG_PH_VERIFY && run_ver > 0, two = real && run_ver > 0;
    ll whole = stage2 ? run_ver : run_all, dn = stage2 ? ver_done : run_over;
    if (real && whole > 0) { pct = (int)(100.0 * (double)dn / (double)whole); if (pct > 100) pct = 100; }
    set_color(Z_BG);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
    SDL_RenderClear(ren);
    ztext(zf_head, L(prog_phase == MG_PH_CLONE ? S_P_CLONE : prog_phase == MG_PH_COPY ? S_P_COPY : S_P_VERIFY), W / 2, ZU(66), Z_SOFT, 1);
    char nm[300] = "";
    if (real) { if (prog_phase == MG_PH_COPY) snprintf(nm, sizeof nm, "%s", run_name); else if (prog_phase == MG_PH_CLONE) snprintf(nm, sizeof nm, "%s", lang ? "Bootloader e partizioni" : "Bootloader and partitions"); else snprintf(nm, sizeof nm, "%s", lang ? "Controllo dei file" : "Checking the files"); }
    else if (prog_phase == MG_PH_COPY && sel_count() > 0) sel_names((int)(pf * sel_count() * 0.999f), nm, sizeof nm);
    else if (prog_phase == MG_PH_CLONE) snprintf(nm, sizeof nm, "%s", lang ? "Bootloader e partizioni" : "Bootloader and partitions");
    else snprintf(nm, sizeof nm, "%s", lang ? "Controllo dei file" : "Checking the files");
    fit(zf_title, nm, W - 120);
    ztext(zf_title, nm, W / 2, 200, Z_TEXT, 1);
    int bx = ZU(90), bw = ZU(934) - bx, by = 300, bh = 22;
    ll tot = b.sys + b.set + b.dat;
    MgBar pb = b;   /* durante il trasferimento la barra e' tutta la migrazione, da 0 a 100%, non lo spazio della scheda */
    if (tot > 0) { pb.f_sys = (float)((double)b.sys / tot); pb.f_set = (float)((double)b.set / tot); pb.f_dat = (float)((double)b.dat / tot); pb.f_red = 0; }
    if (stage2) {   /* verifica: una barra sola, nel colore accent, che parte da zero */
        zrr(bx, by, bw, bh, bh / 2, mixc(Z_BG, Z_TEXT, 14), 255);
        int fw = (int)(bw * (pct / 100.0));
        if (fw >= bh) zrr(bx, by, fw, bh, bh / 2, Z_PILL, 255); else if (fw > 0) { SDL_Rect cr = {bx, by, fw, bh}; SDL_RenderSetClipRect(ren, &cr); zrr(bx, by, bh, bh, bh / 2, Z_PILL, 255); SDL_RenderSetClipRect(ren, NULL); }
    } else draw_bar(bx, by, bw, bh, &pb, &fl, Z_BG);
    if (two) { char st[48]; snprintf(st, sizeof st, lang ? "Passo %d di 2" : "Step %d of 2", stage2 ? 2 : 1); ztext(zf_tiny, st, W / 2, ZU(66) + 30, Z_SOFT, 1); }
    char s1[24], s2[24], t[100], pc[8];
    if (real && whole > 0) { sz(dn, s1, sizeof s1); sz(whole, s2, sizeof s2); }
    else { sz((ll)(tot * (pct / 100.0)), s1, sizeof s1); sz(tot, s2, sizeof s2); }
    snprintf(t, sizeof t, "%s / %s", s1, s2);
    snprintf(pc, sizeof pc, "%d%%", pct);
    ztext(zf_meta, t, bx, by + bh + 26, Z_SUB, 0);
    ztext(zf_meta, pc, bx + bw, by + bh + 26, Z_SUB, 2);
    {   /* velocita' e tempo rimasto (demo: velocita' finta ~24 MB/s; la parte vera la misura dai byte copiati) */
        double mbs = real ? speed_bps / 1048576.0 : 24.0 + 3.0 * sin(SDL_GetTicks() / 900.0);
        double left = real ? (mbs > 0.05 ? (double)(prog_phase == MG_PH_VERIFY ? run_ver - ver_done : (run_all - run_over) + run_ver) / speed_bps : 0) : (double)(tot - (ll)(tot * (pct / 100.0))) / (mbs * 1048576.0);
        int sec = (int)(left + 0.5), mn = sec / 60;
        char sp[100];
        if (real && mbs < 0.05) sp[0] = 0;
        else if (sec >= 60) snprintf(sp, sizeof sp, lang ? "%.0f MB/s · mancano %d min" : "%.0f MB/s · %d min left", mbs, mn + (sec % 60 >= 30));
        else snprintf(sp, sizeof sp, lang ? "%.0f MB/s · mancano %d s" : "%.0f MB/s · %d s left", mbs, sec);
        if (sp[0]) ztext(zf_meta, sp, bx + bw / 2, 408, Z_SOFT, 1);
    }
    ztext(zf_meta, L(S_P_NOOFF), W / 2, 440, Z_WARN, 1);
}
static void draw_end(int ok) {
    set_color(Z_BG);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
    SDL_RenderClear(ren);
    SDL_Color c = ok ? Z_OK : Z_WARN;
    zrr(W / 2 - 28, 70, 56, 56, 28, c, 255);
    if (ok) { for (int o = -1; o <= 1; o++) { SDL_SetRenderDrawColor(ren, Z_BG.r, Z_BG.g, Z_BG.b, 255); SDL_RenderDrawLine(ren, W / 2 - 12, 99 + o, W / 2 - 3, 108 + o); SDL_RenderDrawLine(ren, W / 2 - 3, 108 + o, W / 2 + 13, 88 + o); } }
    else { fill(W / 2 - 3, 84, 6, 20, Z_BG); fill(W / 2 - 3, 110, 6, 6, Z_BG); }
    ztext(zf_title, L(ok ? S_D_T : S_E_T), W / 2, 170, Z_TEXT, 1);
    zwrap(zf_meta, L(ok ? S_D_X : S_E_X), W / 2, 214, 460, 5, 30, Z_SUB, 1);
    int bw = 220, bh = 46, bx = (W - bw) / 2, by = 370;
    zrr(bx, by, bw, bh, ZU(28), Z_PILL, 255);
    int tw = text_w(zf_row, L(ok ? S_K_OFF : S_K_EXIT)), gx = bx + (bw - tw - 28) / 2;
    zrr(gx, by + bh / 2 - 10, 20, 20, 10, mixc(Z_PILL, Z_PILLT, 25), 255);
    ztext(zf_tiny, "A", gx + 10, by + bh / 2, Z_PILLT, 1);
    ztext(zf_row, L(ok ? S_K_OFF : S_K_EXIT), gx + 28, by + bh / 2, Z_PILLT, 0);
}
static TTF_Font *zf_cell;   /* le cifre dentro la batteria: Lexend a 22 unita' del sistema, un quinto piu' grande */
static void draw_battery(void) {   /* come la batteria del sistema (DESIGN 11.12, "Percentage"): corpo 50x30 con contorno di 4, punta 4x10, riempimento 1 unita' dentro, cifre ritagliate; a x960, centrata su y64; misure del sistema x 1,2 (demo: valore finto) */
    const float k = 0.625f * 1.2f;   /* unita' del sistema -> pixel */
    int low = batt <= 10, ci = SDL_GetTicks() >= 0;
    (void)ci;
    SDL_Color col = low ? Z_WARN : Z_SOFT;
    char t[8]; snprintf(t, sizeof t, "%d", batt);
    int tw = text_w(zf_cell, t);
    int bw = (int)(50 * k + 0.5f), bh = (int)(30 * k + 0.5f);
    if (tw + (int)(12 * k) > bw) bw = tw + (int)(12 * k);   /* il corpo cresce per "100" */
    int tipw = (int)(4 * k + 0.5f), tiph = (int)(10 * k + 0.5f);
    int right = ZU(960), cy = ZU(64);
    int bx = right - tipw - 1 - bw, by = cy - bh / 2;
    int th = (int)(4 * k + 0.5f); if (th < 2) th = 2;
    zrr(bx, by, bw, bh, (int)(8 * k), col, 255);
    zrr(bx + th, by + th, bw - 2 * th, bh - 2 * th, (int)(8 * k) - th > 1 ? (int)(8 * k) - th : 1, Z_BG, 255);
    zrr(bx + bw + 1 - 1, cy - tiph / 2, tipw, tiph, (int)(2 * k), col, 255);
    int fx = bx + (int)(5 * k), fy = by + (int)(5 * k), fh = bh - 2 * (int)(5 * k);
    int fmax = bw - (int)(10 * k), fw = fmax * batt / 100; if (fw < (int)(5 * k)) fw = (int)(5 * k);
    zrr(fx, fy, fw, fh, fh / 2 > 1 ? fh / 2 : 1, col, 255);
    int cxm = bx + bw / 2;
    SDL_Rect in = {bx, by, fx + fw - bx, bh}, out = {fx + fw, by, bx + bw - (fx + fw), bh};
    SDL_RenderSetClipRect(ren, &in);   ztext(zf_cell, t, cxm, cy, Z_BG, 1);   /* sul riempimento: le cifre sono ritagliate (colore dello sfondo) */
    SDL_RenderSetClipRect(ren, &out);  ztext(zf_cell, t, cxm, cy, col, 1);     /* oltre: nel colore del contorno */
    SDL_RenderSetClipRect(ren, NULL);
}
static void draw_screen0(void) {
    anim_moving = 0;
    if (mode != M_PROG && mode != M_DONE && mode != M_ERR) { /* le schermate a pannello: la batteria si disegna dopo */ }
    if (mode == M_PROG) { draw_prog(); draw_battery(); return; }
    if (mode == M_DONE) { draw_end(1); draw_battery(); return; }
    if (mode == M_ERR) { draw_end(0); draw_battery(); return; }
    if (mode == M_INTRO) { draw_intro(); draw_battery(); return; }
    if (mode == M_ABOUT) { draw_about(); draw_battery(); return; }
    if (mode == M_DEST) { draw_dest(); draw_battery(); return; }
    draw_sel();
    draw_battery();
    if (mode == M_C1 || mode == M_C2) draw_confirm();
}
static void draw_screen(void) {
    if (cv_w > W || cv_h > H) {   /* schermo non 4:3: tutta la tela col fondo del tema, poi la scena 4:3 al centro */
        SDL_RenderSetViewport(ren, NULL);
        set_color(Z_BG); SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE); SDL_RenderClear(ren);
        SDL_Rect vb = {cv_ox, cv_oy, W, H};
        SDL_RenderSetViewport(ren, &vb);
    }
    draw_screen0();
    if (real && dry) {   /* prova: legge davvero ma non scrive niente */
        const char *t = lang ? "PROVA · non scrive" : "DRY RUN · no writes";
        int tw = text_w(zf_tiny, t);
        zrr(ZU(30), ZU(64) - 11, tw + 18, 22, 11, Z_WARN, 255);
        ztext(zf_tiny, t, ZU(30) + 9, ZU(64), on_warn(), 0);
    }
    if (powering) { zrr(W / 2 - 120, H / 2 - 28, 240, 56, 28, Z_PILL, 255); ztext(zf_meta, L(S_OFFING), W / 2, H / 2, Z_PILLT, 1); }
}

/* ---------- tasti ---------- */
enum { K_NONE, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_A, K_B, K_X, K_Y, K_START, K_PGUP, K_PGDN };
static int key_of(SDL_Keycode k) {
    switch (k) {
    case SDLK_UP: return K_UP; case SDLK_DOWN: return K_DOWN; case SDLK_LEFT: return K_LEFT; case SDLK_RIGHT: return K_RIGHT;
    case SDLK_RETURN: case SDLK_KP_ENTER: return K_A; case SDLK_ESCAPE: return K_B; case SDLK_x: return K_X; case SDLK_y: return K_Y;
    case SDLK_F1: return K_START; case SDLK_PAGEUP: return K_PGUP; case SDLK_PAGEDOWN: return K_PGDN;
    }
    return K_NONE;
}
static void ask_first(void) {
    char a[24], b2[24], tx[300];
    sz(card.dst_bytes, a, sizeof a);
    MgBar b; bar_bits(&b);
    sz(b.sys + b.set + b.dat, b2, sizeof b2);
    snprintf(cf_title, sizeof cf_title, "%s", L(S_C1_T));
    (void)a; snprintf(tx, sizeof tx, L(S_C1_X), b2);
    snprintf(cf_text, sizeof cf_text, "%s", tx);
    snprintf(cf_word, sizeof cf_word, "%s", L(S_C_GO));
    cf_sel = 0; cf_danger = 0; mode = M_C1;   /* prima conferma: tasto normale, colori dell'accent */   /* parte su Annulla */
}
/* ---------- la parte vera: il worker (migrate_worker.py) fa tutto cio' che tocca le schede; qui si lancia e si leggono le sue righe ---------- */
static pid_t wk_pid = 0;
static int wk_fd = -1, wk_len = 0, wk_run = 0, wk_ended = 0;
static char wk_buf[8192];
static Uint32 sp_t[24]; static ll sp_b[24]; static int sp_n = 0;
static void wk_spawn(char *const argv[]) {
    int p[2];
    if (pipe(p)) return;
    wk_pid = fork();
    if (wk_pid == 0) {
        setsid();
        dup2(p[1], 1); dup2(p[1], 2);
        close(p[0]); close(p[1]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(p[1]);
    wk_fd = p[0]; wk_len = 0; wk_ended = 0;
    fcntl(wk_fd, F_SETFL, O_NONBLOCK);
}
static void speed_push(ll over) {
    Uint32 now = SDL_GetTicks();
    if (sp_n == 24) { memmove(sp_t, sp_t + 1, 23 * sizeof *sp_t); memmove(sp_b, sp_b + 1, 23 * sizeof *sp_b); sp_n--; }
    sp_t[sp_n] = now; sp_b[sp_n++] = over;
    while (sp_n > 2 && now - sp_t[0] > 5000) { memmove(sp_t, sp_t + 1, (sp_n - 1) * sizeof *sp_t); memmove(sp_b, sp_b + 1, (sp_n - 1) * sizeof *sp_b); sp_n--; }
    if (sp_n >= 2 && sp_t[sp_n - 1] > sp_t[0]) speed_bps = (double)(sp_b[sp_n - 1] - sp_b[0]) * 1000.0 / (double)(sp_t[sp_n - 1] - sp_t[0]);
}
static void wk_fail(const char *m) { snprintf(err_msg, sizeof err_msg, "%s", m); mode = M_ERR; wk_run = 0; }
static void wk_line(char *l) {
    ll a, b, c, d, e;
    int poff = 0;
    char w1[64], nm[200];
    if (!strncmp(l, "SRC ", 4) && sscanf(l + 4, "%lld %lld", &a, &b) == 2) { card.src_bytes = a; card.src_used = b; }
    else if (!strncmp(l, "BATT ", 5) && sscanf(l + 5, "%lld %lld", &a, &b) == 2) { batt = (int)a; charging_now = (int)b; }
    else if (!strncmp(l, "DST ", 4) && sscanf(l + 4, "%lld %lld %lld %lld %lld", &a, &b, &c, &d, &e) == 5) {
        if (!a) { dst_mode = 2; card.dst_bytes = 0; } else { dst_mode = 0; card.dst_bytes = b * MG_SECTOR; dst_parts = (int)c; dst_used = d; dst_has_sys = (int)e; }
    }
    else if (!strncmp(l, "SYSFILES ", 9) && sscanf(l + 9, "%lld", &a) == 1) model.sys_files = a;
    else if (!strncmp(l, "SCAN ", 5)) snprintf(scan_name, sizeof scan_name, "%s", l + 5);
    else if (!strncmp(l, "ITEM ", 5)) {
        int g, off = 0;
        if (sscanf(l + 5, "%d %63s %lld %n", &g, w1, &a, &off) >= 3 && off > 0) {
            snprintf(nm, sizeof nm, "%s", l + 5 + off);
            if (g == 0) mg_add(&model, "ZyperOS", MG_SYS_BYTES, MG_G_SYS, -1, 1);
            else if (g == 1) mg_add(&model, ".userdata", a, MG_G_SET, -1, 1);
            else if (!strcmp(w1, "-")) { if (a > 0 || !strcmp(nm, "Roms")) { int k = mg_add(&model, nm, a, MG_G_DAT, -1, 1); if (!strcmp(nm, "Roms")) roms_idx = k; } }
            else if (roms_idx >= 0 && a > 0) mg_add(&model, nm, a, MG_G_DAT, roms_idx, 1);   /* le cartelle vuote non si elencano: il worker le ricrea comunque */
        }
    }
    else if (!strcmp(l, "END")) { scanning = 0; cur = 0; scr_t = 0; build_rows(); }
    else if (!strncmp(l, "PLAN ", 5) && sscanf(l + 5, "%lld %lld %lld", &a, &b, &c) >= 2) { run_clone = a; run_copy = b; run_ver = c > 0 ? c : 0; run_all = a + b; run_over = 0; sp_n = 0; speed_bps = 0; }
    else if (!strncmp(l, "PH ", 3)) { prog_phase = !strcmp(l + 3, "clone") ? MG_PH_CLONE : !strcmp(l + 3, "copy") ? MG_PH_COPY : MG_PH_VERIFY; prog_pff = 0; sp_n = 0; speed_bps = 0; if (prog_phase == MG_PH_VERIFY) { run_over = run_all; ver_done = 0; } }
    else if (!strncmp(l, "P ", 2) && sscanf(l + 2, "%lld %lld %n", &a, &b, &poff) >= 2) {
        prog_pff = b > 0 ? (float)((double)a / (double)b) : 1.0f;
        if (prog_pff > 1) prog_pff = 1;
        if (poff > 0 && prog_phase == MG_PH_COPY && l[2 + poff]) snprintf(run_name, sizeof run_name, "%s", l + 2 + poff);
        if (prog_phase == MG_PH_CLONE) run_over = a; else if (prog_phase == MG_PH_COPY) run_over = run_clone + a; else { run_over = run_all; ver_done = a; }
        speed_push(prog_phase == MG_PH_VERIFY ? ver_done : run_over);
    }
    else if (!strcmp(l, "DONE")) { mode = M_DONE; wk_run = 0; }
    else if (!strncmp(l, "ERR ", 4)) wk_fail(l + 4);
}
static void wk_poll(void) {
    if (wk_fd < 0) return;
    for (;;) {
        ssize_t n = read(wk_fd, wk_buf + wk_len, sizeof wk_buf - 1 - wk_len);
        if (n > 0) {
            wk_len += (int)n; wk_buf[wk_len] = 0;
            char *st = wk_buf, *nl;
            while ((nl = strchr(st, '\n'))) { *nl = 0; wk_line(st); st = nl + 1; }
            wk_len = (int)strlen(st); memmove(wk_buf, st, wk_len + 1);
            if (wk_len >= (int)sizeof wk_buf - 1) wk_len = 0;
        } else if (n == 0) {   /* il worker e' finito */
            close(wk_fd); wk_fd = -1;
            int stt = 0; if (wk_pid > 0) waitpid(wk_pid, &stt, 0);
            wk_pid = 0;
            if (scanning) { scanning = 0; dst_mode = 2; card.dst_bytes = 0; snprintf(scan_name, sizeof scan_name, "%s", "scan"); }
            if (wk_run && mode == M_PROG) wk_fail("il worker e' terminato senza finire");
            return;
        } else return;
    }
}
static void wk_cmd(const char *mode_, const char *extra1, const char *extra2) {   /* python3 -I DIR/migrate_worker.py MODE ... */
    char script[600]; snprintf(script, sizeof script, "%s/migrate_worker.py", appdir);
    char *argv[16]; int n = 0;
    argv[n++] = "python3"; argv[n++] = "-I"; argv[n++] = script; argv[n++] = (char *)mode_;
    if (extra1) argv[n++] = (char *)extra1;
    if (extra2) argv[n++] = (char *)extra2;
    argv[n] = NULL;
    wk_spawn(argv);
}
static void scan_start(void) {
    if (wk_fd >= 0) return;
    memset(&model, 0, sizeof model); memset(&card, 0, sizeof card);
    roms_idx = -1; exp_data = exp_roms = 0; dst_mode = 2; dst_has_sys = 0; scanning = 1; scan_name[0] = 0;
    wk_cmd("scan", dry ? NULL : "--unmount", NULL);
}
static void write_paths(const char *file, int *with_sys) {
    FILE *f = fopen(file, "w");
    if (!f) return;
    *with_sys = mg_sys_selected(&model);
    for (int i = 0; i < model.n; i++) {
        const MgItem *x = &model.it[i];
        if (strchr(x->name, '\n')) continue;
        if (x->group == MG_G_SYS) { if (x->sel) fprintf(f, "ZyperOS\n"); }
        else if (x->group == MG_G_SET) { if (x->sel) fprintf(f, "%s\n", x->name); }
        else if (x->parent < 0) {
            int nc = mg_nchildren(&model, i);
            if (!nc) { if (x->sel) fprintf(f, "%s\n", x->name); continue; }
            int on = 0;
            for (int k = 0; k < model.n; k++) if (model.it[k].parent == i && model.it[k].sel) on++;
            if (on == nc) fprintf(f, "%s\n", x->name);
            else for (int k = 0; k < model.n; k++) if (model.it[k].parent == i && model.it[k].sel && !strchr(model.it[k].name, '\n')) fprintf(f, "%s/%s\n", x->name, model.it[k].name);
        }
    }
    fclose(f);
}
static void start_progress(void) {
    mode = M_PROG; prog_phase = MG_PH_CLONE; prog_pf = 0; prog_pff = -1; prog_t0 = SDL_GetTicks();
    if (!real) { prog_demo = 1; return; }
    prog_demo = 0; wk_run = 1; run_name[0] = 0; err_msg[0] = 0; run_over = run_all = 0; speed_bps = 0; sp_n = 0;
    const char *pf = "/tmp/zmig-paths.txt";
    int ws = 0; write_paths(pf, &ws);
    char ds[40], ss[8]; snprintf(ds, sizeof ds, "%lld", card.dst_bytes / MG_SECTOR); snprintf(ss, sizeof ss, "%d", ws);
    char script[600]; snprintf(script, sizeof script, "%s/migrate_worker.py", appdir);
    char *argv[20]; int n = 0;
    argv[n++] = "python3"; argv[n++] = "-I"; argv[n++] = script; argv[n++] = "run";
    argv[n++] = "--dst-sectors"; argv[n++] = ds; argv[n++] = "--sys"; argv[n++] = ss; argv[n++] = "--paths"; argv[n++] = (char *)pf;
    argv[n++] = "--verify"; argv[n++] = verify_full ? "full" : "quick";
    if (dry) argv[n++] = "--dry-run";
    argv[n] = NULL;
    wk_spawn(argv);
}
static void hold_done(void) {   /* A tenuto abbastanza: avanti */
    hold_t0 = 0; hint_until = 0; rel_t0 = 0;
    if (mode == M_C1) {
        snprintf(cf_title, sizeof cf_title, "%s", L(S_C2_T));
        { char d[24]; sz(card.dst_bytes, d, sizeof d); snprintf(cf_text, sizeof cf_text, L(S_C2_X), d); }
        snprintf(cf_word, sizeof cf_word, "%s", L(S_C_GO2));
        cf_sel = 0; cf_danger = 1; mode = M_C2;
    } else if (mode == M_C2) start_progress();
}
static void hold_tick(void) { if ((mode == M_C1 || mode == M_C2) && hold_t0 && SDL_GetTicks() - hold_t0 >= HOLD_MS) hold_done(); }
static void hold_release(void) {   /* A rilasciato: se non era finita, compare "Tieni A" per un attimo */
    if (hold_t0 && (mode == M_C1 || mode == M_C2)) { rel_f = hold_pf(); rel_t0 = SDL_GetTicks(); hint_until = SDL_GetTicks() + 2200; }
    hold_t0 = 0;
}
static void tick_progress(void) {   /* demo: l'avanzamento scorre da solo (tre fasi); la parte vera lo guidera' con i byte copiati */
    if (mode != M_PROG || !prog_demo || getenv("MIGRATE_SHOT")) return;
    Uint32 t = SDL_GetTicks() - prog_t0;
    const Uint32 d0 = 3000, d1 = 6000, d2 = 2000;
    if (t < d0) { prog_phase = MG_PH_CLONE; prog_pf = (int)(t * 100 / d0); }
    else if (t < d0 + d1) { prog_phase = MG_PH_COPY; prog_pf = (int)((t - d0) * 100 / d1); }
    else if (t < d0 + d1 + d2) { prog_phase = MG_PH_VERIFY; prog_pf = (int)((t - d0 - d1) * 100 / d2); }
    else mode = M_DONE;
}
static void handle(int k, int repeat) {
    int act = (k == K_A || k == K_B || k == K_X || k == K_Y || k == K_START) && !repeat;
    if (mode == M_INTRO) {
        if (act && k == K_A) { mode = M_DEST; if (real) scan_start(); }
        else if (act && k == K_X) mode = M_ABOUT;
        else if (act && k == K_B) running = 0;
    } else if (mode == M_ABOUT) {
        if (act && (k == K_B || k == K_A)) mode = M_INTRO;
        else if (act && k == K_Y) lang_cycle();
    } else if (mode == M_DEST) {
        if (act && k == K_A && real && !scanning && dst_check() != MG_OK) scan_start();   /* scheda non pronta: A rilegge */
        else if (act && k == K_A && !scanning && dst_check() == MG_OK) { mode = M_SEL; exp_data = exp_roms = 0; cur = 0; build_rows(); scr_t = 0; clampview(); }
        else if (act && k == K_B) mode = M_INTRO;
    } else if (mode == M_SEL) {
        if (k == K_UP) move_cur(-1);
        else if (k == K_DOWN) move_cur(1);
        else if (k == K_PGUP) { for (int i = 0; i < 4; i++) move_cur(-1); }
        else if (k == K_PGDN) { for (int i = 0; i < 4; i++) move_cur(1); }
        else if (!repeat && k == K_RIGHT && row_is_folder(rows[cur].idx)) {   /* destra apre la sezione sotto la riga: A resta sempre "scegli/togli" */
            int i = rows[cur].idx;
            if (row_expanded(i)) move_cur(1);
            else { if (i == DATA_ROW) exp_data = 1; else exp_roms = 1; build_rows(); keep_cursor_on(i); clampview(); }
        } else if (!repeat && k == K_LEFT) {   /* sinistra chiude la sezione; da una voce interna sale alla sua riga */
            int i = rows[cur].idx;
            if (row_is_folder(i) && row_expanded(i)) { if (i == DATA_ROW) { exp_data = 0; exp_roms = 0; } else exp_roms = 0; build_rows(); keep_cursor_on(i); clampview(); }
            else if (row_parent(i) != -1 || (i >= 0 && model.it[i].group == MG_G_DAT)) { int pr = row_parent(i); keep_cursor_on(pr == -1 ? DATA_ROW : pr); clampview(); }
        } else if (act && k == K_Y) {   /* Y sceglie/toglie, A va avanti */
            int i = rows[cur].idx;
            if (i == VERIFY_ROW) verify_full = !verify_full;
            else if (i == DATA_ROW) data_toggle();
            else if (!sys_locked(i)) mg_toggle(&model, i);
        } else if (act && k == K_A) { MgBar b; if (bar_bits(&b) && mg_any_selected(&model)) ask_first(); }
        else if (act && k == K_B) mode = M_DEST;
    } else if (mode == M_C1 || mode == M_C2) {
        if (k == K_LEFT) cf_sel = 0; else if (k == K_RIGHT) cf_sel = 1;
        else if (act && k == K_B) mode = M_SEL;   /* B non conferma mai */
        else if (act && k == K_A) {
            if (cf_sel == 0) mode = M_SEL;
            else if (mode == M_C1) hold_done();   /* prima conferma: un tocco */
            else if (!hold_t0) hold_t0 = SDL_GetTicks();   /* seconda, quella che cancella: si conferma TENENDO A */
        }
    } else if (mode == M_DONE || mode == M_ERR) {
        if (mode == M_DONE && real && !dry) {   /* A spegne la console (cosi' non si tolgono le schede accese), B esce */
            if (act && k == K_A && !powering) { powering = 1; if (system("sync; poweroff >/dev/null 2>&1 &")) {} }
            else if (act && k == K_B && !powering) running = 0;
        } else if (act && (k == K_A || k == K_B)) running = 0;
    }
}
static int key_by_name(const char *t) {
    static const struct { const char *n; int k; } M[] = {{"up", K_UP}, {"down", K_DOWN}, {"left", K_LEFT}, {"right", K_RIGHT}, {"a", K_A}, {"b", K_B}, {"x", K_X},
                                                         {"y", K_Y}, {"start", K_START}, {"pgup", K_PGUP}, {"pgdn", K_PGDN}};
    for (unsigned i = 0; i < sizeof M / sizeof *M; i++) if (!strcmp(t, M[i].n)) return M[i].k;
    return K_NONE;
}

/* ---------- avvio ---------- */
static TTF_Font *open_one(const char *p, int sz_) { return TTF_OpenFont(p, sz_); }
static int open_fonts(void) {
    char p[PATH_MAX + 32];
    const char *fe = getenv("MIGRATE_FONTS");
    const char *dirs[] = {fe && *fe ? fe : NULL, appdir, "/mnt/SDCARD/ZyperOS", "/mnt/sdcard/ZyperOS", "/roms/ports/ZyperOS", "."};
    for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++) {   /* title.ttf = Lexend SemiBold, menu.ttf = Lexend Regular, come ZyperOS */
        if (!dirs[i]) continue;
        snprintf(p, sizeof p, "%s/title.ttf", dirs[i]); zf_title = open_one(p, 38);
        snprintf(p, sizeof p, "%s/menu.ttf", dirs[i]);
        zf_head = open_one(p, 34); zf_row = open_one(p, 31); zf_meta = open_one(p, 23); zf_small = open_one(p, 18); zf_tiny = open_one(p, 15); zf_cell = open_one(p, 17);
        if (zf_title && zf_head && zf_row && zf_meta && zf_small && zf_tiny) return 1;
    }
    const char *fb[] = {getenv("MIGRATE_FONT"), "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/System/Library/Fonts/Supplemental/Arial.ttf", "/Library/Fonts/Arial.ttf"};
    for (unsigned i = 0; i < sizeof fb / sizeof *fb; i++) {
        if (!fb[i] || !*fb[i]) continue;
        zf_title = open_one(fb[i], 36); zf_head = open_one(fb[i], 30); zf_row = open_one(fb[i], 26); zf_meta = open_one(fb[i], 20); zf_small = open_one(fb[i], 16); zf_tiny = open_one(fb[i], 13); zf_cell = open_one(fb[i], 15);
        if (zf_title && zf_head && zf_row && zf_meta && zf_small && zf_tiny) return 1;
    }
    return 0;
}
static void save_shot(void) {
    if (!shot_surf) return;
    SDL_RenderPresent(ren);
    SDL_SaveBMP(shot_surf, getenv("MIGRATE_SHOT"));
}
int main(int argc, char **argv) {
    if (argc > 1) snprintf(appdir, sizeof appdir, "%s", argv[1]);
    const char *a = getenv("R36S_ACCENT");
    if (a) { int r, g, b; if (sscanf(a, "%d,%d,%d", &r, &g, &b) == 3) accent = RGB(r & 255, g & 255, b & 255); }
    const char *t = getenv("R36S_THEME_DEFAULT"); sys_dark = t && atoi(t) == 1;
    const char *tn = getenv("R36S_TONE"); tone = tn ? atoi(tn) - 1 : 0; if (tone < 0 || tone > 2) tone = 0;
    const char *cr = getenv("R36S_CORNERS"); square = cr && !strcmp(cr, "square");
    lang_load(); set_lang();
    { char vp[PATH_MAX + 16]; snprintf(vp, sizeof vp, "%s/version.txt", appdir); FILE *vf = fopen(vp, "r"); if (vf) { if (fgets(version, sizeof version, vf)) version[strcspn(version, "\r\n ")] = 0; fclose(vf); } }
    const char *shot = getenv("MIGRATE_SHOT");
    real = !shot && !getenv("MIGRATE_DEMO"); dry = real && getenv("MIGRATE_DRY") != NULL;
    if (real) {
        FILE *cf = fopen("/proc/cmdline", "r");
        if (cf) { size_t n = fread(cmdline, 1, sizeof cmdline - 1, cf); cmdline[n] = 0; fclose(cf); }
        dst_mode = 2;
    } else build_demo();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 3; }
    if (!shot && pad_init() < 0) { fprintf(stderr, "pad: nessun controller\n"); SDL_Quit(); return 4; }
    if (TTF_Init() != 0) return 3;
    SDL_Window *win = NULL;
    if (shot) {
        int shw = W, shh = H; { const char *pn = getenv("MIGRATE_PANEL"); if (pn) sscanf(pn, "%dx%d", &shw, &shh); }   /* prove: schermo finto */
        shot_surf = SDL_CreateRGBSurfaceWithFormat(0, shw, shh, 32, SDL_PIXELFORMAT_ARGB8888);
        ren = shot_surf ? SDL_CreateSoftwareRenderer(shot_surf) : NULL;
        if (!ren) return 3;
    } else {
        Uint32 wf = 0;
#ifndef __APPLE__
        wf = SDL_WINDOW_FULLSCREEN_DESKTOP;
#endif
        win = SDL_CreateWindow("Migrate", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, wf);
        if (!win) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return 3; }
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        if (!ren) return 3;
    }
    {   /* la risoluzione si legge dal sistema, mai presupposta: 16:9 = tela piu' larga, quadrato = piu' alta */
        int sw = W, sh = H;
        if (SDL_GetRendererOutputSize(ren, &sw, &sh) != 0 || sw < 1 || sh < 1) { sw = W; sh = H; }
        if ((long)sw * H >= (long)sh * W) { cv_h = H; cv_w = (int)((long)H * sw / sh); if (cv_w < W) cv_w = W; }
        else { cv_w = W; cv_h = (int)((long)W * sh / sw); if (cv_h < H) cv_h = H; }
        cv_ox = (cv_w - W) / 2; cv_oy = (cv_h - H) / 2;
        fprintf(stderr, "schermo %dx%d, tela %dx%d\n", sw, sh, cv_w, cv_h);
        SDL_RenderSetLogicalSize(ren, cv_w, cv_h);
    }
    SDL_ShowCursor(SDL_DISABLE);
    if (!open_fonts()) { fprintf(stderr, "font non trovato (MIGRATE_FONTS o MIGRATE_FONT)\n"); return 3; }
    apply_theme();
    build_rows();
    gl_snap(&g_scr, 0); gl_snap(&g_pill, 0);
    if (shot) {
        const char *keys = getenv("MIGRATE_KEYS");
        char buf[1024];
        snprintf(buf, sizeof buf, "%s", keys ? keys : "");
        for (char *tok = strtok(buf, ","); tok && running; tok = strtok(NULL, ",")) {
            if (!strncmp(tok, "prog:", 5)) { int ph = 0, pf = 0; sscanf(tok + 5, "%d:%d", &ph, &pf); mode = M_PROG; prog_phase = ph; prog_pf = pf; prog_demo = 0;
                if (getenv("MIGRATE_TWO")) { real = 1; run_clone = 1000; run_copy = 9000; run_all = 10000; run_ver = 10000; run_over = ph == MG_PH_VERIFY ? 10000 : (ll)pf * 100; ver_done = ph == MG_PH_VERIFY ? (ll)pf * 100 : 0; speed_bps = 24e6; if (ph == MG_PH_COPY) snprintf(run_name, sizeof run_name, "Roms/Game Boy Advance"); } }
            else if (!strncmp(tok, "hold:", 5)) hold_force = atoi(tok + 5) / 100.0f;
            else if (!strcmp(tok, "done")) mode = M_DONE;
            else if (!strcmp(tok, "err")) mode = M_ERR;
            else if (key_by_name(tok)) handle(key_by_name(tok), 0);
        }
        an_force = 1.0f;
        draw_screen();
        save_shot();
        return 0;
    }
    while (running) {
        wk_poll();
        tick_progress();
        hold_tick();
        draw_screen();
        SDL_RenderPresent(ren);
        SDL_Event ev;
        if (!SDL_WaitEventTimeout(&ev, mode == M_PROG || wk_fd >= 0 ? 40 : hold_t0 || rel_t0 || SDL_GetTicks() < hint_until ? 16 : anim_moving ? 8 : 100)) continue;
        do {
            if (ev.type == SDL_QUIT) running = 0;
            else if (ev.type == SDL_KEYDOWN) handle(key_of(ev.key.keysym.sym), ev.key.repeat);
            else if (ev.type == SDL_KEYUP && key_of(ev.key.keysym.sym) == K_A) hold_release();
        } while (running && SDL_PollEvent(&ev));
    }
    SDL_DestroyRenderer(ren);
    if (win) SDL_DestroyWindow(win);
    TTF_Quit();
    SDL_Quit();
    return 0;
}

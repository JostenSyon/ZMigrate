/* Tasti dalla console senza gptokeyb/PortMaster (solo se R36S_PAD=1, cioe' su ZyperOS): legge il pad con
 * SDL_GameController e lo traduce in tasti della tastiera, cosi' il resto dell'interfaccia non cambia.
 * A = Invio, B = Esc, X = x, Y = y, croce e stick sinistro = frecce, L1/R1 = pagina su/giu, Start = F1.
 * Tenendo premuta una direzione i tasti si ripetono (ritardo 400 ms, poi uno ogni 90 ms).
 * Va incluso dopo SDL.h: ridefinisce SDL_PollEvent, SDL_WaitEvent e SDL_WaitEventTimeout. */
#ifndef R36S_PAD_H
#define R36S_PAD_H
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int pad_enabled = 0, pad_count = 0;
static SDL_Keycode pad_held = 0;
static Uint32 pad_next = 0;
static int pad_axis[2];   /* ultima direzione dello stick: [0] orizzontale, [1] verticale (-1, 0, 1) */

static void pad_open(int idx) {
    if (!SDL_IsGameController(idx)) {
        char g[40];
        SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(idx), g, sizeof g);
        fprintf(stderr, "pad: '%s' (%s) non ha una mappatura\n", SDL_JoystickNameForIndex(idx), g);
        return;
    }
    if (SDL_GameControllerOpen(idx)) pad_count++;
    fprintf(stderr, "pad: %s\n", SDL_GameControllerNameForIndex(idx));
}

/* da chiamare dopo SDL_Init(VIDEO): 1 se il pad e' attivo e ne ha trovato uno, 0 se spento, -1 se non ne ha trovati */
static int pad_init(void) {
    if (!getenv("R36S_PAD")) return 0;
    pad_enabled = 1;
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) { fprintf(stderr, "pad: %s\n", SDL_GetError()); return -1; }
    const char *f = getenv("SDL_GAMECONTROLLERCONFIG_FILE");
    if (f && *f) SDL_GameControllerAddMappingsFromFile(f);
    for (int i = 0; i < SDL_NumJoysticks(); i++) pad_open(i);
    fprintf(stderr, "pad: %d joystick, %d controller\n", SDL_NumJoysticks(), pad_count);
    return pad_count > 0 ? 1 : -1;
}

static SDL_Keycode pad_button_key(int b) {
    switch (b) {
    case SDL_CONTROLLER_BUTTON_A: return SDLK_RETURN;
    case SDL_CONTROLLER_BUTTON_B: return SDLK_ESCAPE;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return SDLK_UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return SDLK_DOWN;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return SDLK_LEFT;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return SDLK_RIGHT;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return SDLK_PAGEUP;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return SDLK_PAGEDOWN;
    case SDL_CONTROLLER_BUTTON_X: return SDLK_x;
    case SDL_CONTROLLER_BUTTON_Y: return SDLK_y;
    case SDL_CONTROLLER_BUTTON_START: return SDLK_F1;
    default: return 0;
    }
}

static void pad_make(SDL_Event *e, SDL_Keycode k, int down, int repeat) {
    memset(e, 0, sizeof *e);
    e->type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e->key.state = down ? SDL_PRESSED : SDL_RELEASED;
    e->key.repeat = (Uint8)repeat;
    e->key.keysym.sym = k;
    e->key.keysym.scancode = SDL_GetScancodeFromKey(k);
}

/* 1 se l'evento e' da consegnare (eventualmente tradotto in tasto), 0 se va scartato */
static int pad_convert(SDL_Event *e) {
    if (!pad_enabled) return 1;
    switch (e->type) {
    case SDL_CONTROLLERDEVICEADDED: pad_open(e->cdevice.which); return 0;
    case SDL_CONTROLLERBUTTONDOWN: case SDL_CONTROLLERBUTTONUP: {
        SDL_Keycode k = pad_button_key(e->cbutton.button);
        int down = e->type == SDL_CONTROLLERBUTTONDOWN;
        if (!k) return 0;
        if (down) { pad_held = k; pad_next = SDL_GetTicks() + 400; } else if (pad_held == k) pad_held = 0;
        pad_make(e, k, down, 0);
        return 1;
    }
    case SDL_CONTROLLERAXISMOTION: {
        int ax = e->caxis.axis, v = e->caxis.value;
        if (ax != SDL_CONTROLLER_AXIS_LEFTX && ax != SDL_CONTROLLER_AXIS_LEFTY) return 0;
        int i = ax == SDL_CONTROLLER_AXIS_LEFTX ? 0 : 1;
        int dir = v > 16000 ? 1 : v < -16000 ? -1 : 0;
        if (dir == pad_axis[i]) return 0;
        SDL_Keycode old = pad_axis[i] ? (i == 0 ? (pad_axis[i] > 0 ? SDLK_RIGHT : SDLK_LEFT) : (pad_axis[i] > 0 ? SDLK_DOWN : SDLK_UP)) : 0;
        SDL_Keycode now = dir ? (i == 0 ? (dir > 0 ? SDLK_RIGHT : SDLK_LEFT) : (dir > 0 ? SDLK_DOWN : SDLK_UP)) : 0;
        pad_axis[i] = dir;
        if (now) { pad_held = now; pad_next = SDL_GetTicks() + 400; pad_make(e, now, 1, 0); return 1; }
        if (old && pad_held == old) pad_held = 0;
        if (old) { pad_make(e, old, 0, 0); return 1; }
        return 0;
    }
    default: return 1;
    }
}

static int pad_repeat(SDL_Event *e) {
    if (!pad_enabled || !pad_held || SDL_GetTicks() < pad_next) return 0;
    pad_next = SDL_GetTicks() + 90;
    pad_make(e, pad_held, 1, 1);
    return 1;
}

static int pad_poll(SDL_Event *e) {
    while (SDL_PollEvent(e)) if (pad_convert(e)) return 1;
    return pad_repeat(e);
}

/* ms < 0: aspetta per sempre */
static int pad_wait(SDL_Event *e, int ms) {
    Uint32 end = SDL_GetTicks() + (Uint32)ms;
    for (;;) {
        if (SDL_WaitEventTimeout(e, 25)) { if (pad_convert(e)) return 1; }
        else if (pad_repeat(e)) return 1;
        if (ms >= 0 && (Sint32)(SDL_GetTicks() - end) >= 0) return 0;
    }
}

#define SDL_PollEvent(e) pad_poll(e)
#define SDL_WaitEvent(e) pad_wait((e), -1)
#define SDL_WaitEventTimeout(e, t) pad_wait((e), (t))
#endif

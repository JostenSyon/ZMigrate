/* Animazione delle liste di Files: stessi tempi e stessa curva della Toolbox e di ZyperOS (zyperos-ui-componenti.md, token "quick"):
 * 120 ms con la curva "out" 1 - (1-t)^5, piu' corta col tasto tenuto (120 ms a 90 ms di ripetizione, 40 ms a 30 ms).
 * Nessuna dipendenza da SDL: il tempo (in ms) lo passa chi chiama. Interrompibile: se il traguardo cambia a meta', si riparte
 * da dove si e' arrivati, quindi non si accumula ritardo. */
#ifndef FILES_ANIM_H
#define FILES_ANIM_H

#define AN_QUICK_MS 120

/* uscita alla radice: B tenuto premuto; la barra compare dopo FILES_EXIT_BAR_MS e si riempie fino a FILES_EXIT_HOLD_MS */
#define FILES_EXIT_HOLD_MS 1200
#define FILES_EXIT_BAR_MS 450

typedef struct { float from, to, cur; unsigned t0; int dur, init; } Glide;

static float an_force = -1;   /* prova: se >= 0 e' la frazione (0..1) del percorso, invece del tempo vero */

static inline float an_ease_out(float t) { float u = 1 - t; return 1 - u * u * u * u * u; }

/* durata della scorsa dato il tempo dall'ultima pressione di Su/Giu (la ripetizione: 90 ms, poi 50, poi 30) */
static inline int an_glide_ms(unsigned since_last_ms) {
    return since_last_ms >= 90 ? AN_QUICK_MS : since_last_ms < 30 ? 40 : (int)(AN_QUICK_MS * since_last_ms / 90);
}
static inline void gl_snap(Glide *g, float v) { g->from = g->to = g->cur = v; g->init = 1; g->dur = 0; }
/* valore al tempo now verso "target" (dur ms); se il traguardo e' cambiato riparte dalla posizione attuale */
static inline float gl_to(Glide *g, float target, unsigned now, int dur) {
    if (!g->init) gl_snap(g, target);
    if (target != g->to) { g->from = g->cur; g->to = target; g->t0 = now; g->dur = dur; }
    float t = an_force >= 0 && g->cur != g->to ? an_force : g->dur > 0 ? (now - g->t0) / (float)g->dur : 1;
    if (t >= 1) { g->cur = g->to; return g->cur; }
    g->cur = g->from + (g->to - g->from) * an_ease_out(t);
    return g->cur;
}
static inline int gl_active(const Glide *g) { return g->init && g->cur != g->to; }

#endif

/* ZMigrate: logica pura (nessuna SDL, nessun accesso a dispositivi). Tutto quello che decide "si puo' o non si puo'" e tutti i
 * numeri che la UI disegna stanno qui, cosi' si provano sul Mac con file immagine e valori finti (tests/test_logic.c).
 * Niente scrive su /dev/mmcblk0: questo file non scrive niente da nessuna parte. */
#ifndef MIGRATE_LOGIC_H
#define MIGRATE_LOGIC_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

typedef long long ll;

/* ---------- layout della scheda (provato a mano sulla console) ---------- */
#define MG_SECTOR 512LL
#define MG_SYS_SECTORS 2260992LL                 /* i primi settori = TUTTO il sistema: bootloader, p1 boot, p2 e p4 squashfs */
#define MG_SYS_BYTES (MG_SYS_SECTORS * MG_SECTOR) /* 1157627904 = 1104 MiB esatti */
#define MG_MBR_MAX_SECTORS 0xFFFFFFFFLL          /* la tabella MBR indirizza al massimo 2 TiB */
#define MG_MIN_DATA_BYTES (64LL << 20)           /* pavimento della partizione dati: oltre al sistema deve esistere; il resto lo decide mg_bar/mg_check dai dati scelti */
#define MG_BATT_MIN 30                           /* % minima senza alimentazione collegata */

#define MG_SRC_DEV "/dev/mmcblk0"                /* SD1: mai scritta */
#define MG_DST_DEV "/dev/mmcblk1"                /* slot 2: l'unica destinazione ammessa */

/* ---------- codici di rifiuto ---------- */
enum {
    MG_OK = 0,
    MG_E_NODEV,       /* nessuna scheda nello slot 2 */
    MG_E_NAME,        /* il dispositivo non e' mmcblk1 */
    MG_E_ISROOT,      /* e' il disco da cui si avvia, o la sorgente */
    MG_E_NOTBIGGER,   /* non piu' usato dalla 1.1.0: una scheda piu' piccola va bene se ci stanno sistema e dati scelti */
    MG_E_TOOBIG,      /* oltre i 2 TiB dell'MBR */
    MG_E_TOOSMALL,    /* non ci stanno i dati scelti */
    MG_E_BATTERY,     /* batteria bassa e non in carica */
    MG_E_NOSEL,       /* niente di scelto */
    MG_E_CHANGED,     /* la scheda non e' piu' quella riconosciuta */
    MG_E_NOTREADY     /* senza Sistema: la scheda non e' gia' pronta (partizione ZYPEROS) */
};

/* "/dev/mmcblk0p2" -> "/dev/mmcblk0"; "/dev/sda1" -> "/dev/sda"; un disco intero resta com'e'. 0 se non riconosciuto. */
static int mg_disk_of(const char *dev, char *out, size_t n) {
    if (!dev || strncmp(dev, "/dev/", 5) || strlen(dev) < 8 || strlen(dev) >= n) return 0;
    for (const char *p = dev + 5; *p; p++) if (!(isalnum((unsigned char)*p) || *p == '-' || *p == '_')) return 0;   /* niente "..", "/" e simili */
    snprintf(out, n, "%s", dev);
    size_t l = strlen(out);
    if (!strncmp(dev, "/dev/mmcblk", 11) || !strncmp(dev, "/dev/nvme", 9) || !strncmp(dev, "/dev/loop", 9)) {
        char *p = strrchr(out, 'p');
        if (p && p > out + 5 && isdigit((unsigned char)p[1]) && isdigit((unsigned char)p[-1])) *p = 0;   /* ...blk0p2 -> ...blk0 */
    } else {
        while (l > 8 && isdigit((unsigned char)out[l - 1])) out[--l] = 0;   /* sda1 -> sda */
    }
    return 1;
}

/* disco di root dalla riga di comando del kernel ("... root=/dev/mmcblk0p2 rootwait ..."); 0 se non c'e' */
static int mg_root_disk(const char *cmdline, char *out, size_t n) {
    const char *p = cmdline ? strstr(cmdline, "root=") : NULL;
    while (p && p != cmdline && p[-1] != ' ' && p[-1] != '\t') p = strstr(p + 1, "root=");
    if (!p) return 0;
    char dev[64];
    size_t k = 0;
    for (p += 5; *p && *p != ' ' && *p != '\t' && *p != '\n' && k < sizeof dev - 1; p++) dev[k++] = *p;
    dev[k] = 0;
    return mg_disk_of(dev, out, n);
}

/* la destinazione si riconosce per NOME e per DIMENSIONE; la UI non le fa mai digitare. Prima di scrivere si rilegge e si confronta. */
static int mg_recheck(const char *exp_name, ll exp_sectors, const char *now_name, ll now_sectors) {
    return exp_name && now_name && !strcmp(exp_name, now_name) && exp_sectors == now_sectors && now_sectors > 0 ? MG_OK : MG_E_CHANGED;
}

/* ---------- tabella delle partizioni di destinazione ---------- */
typedef struct { ll start[5], size[5]; } MgTable;   /* indici 1..4 */
static int mg_table(ll total_sectors, MgTable *t) {
    if (total_sectors > MG_MBR_MAX_SECTORS) return MG_E_TOOBIG;
    if (total_sectors < MG_SYS_SECTORS + MG_MIN_DATA_BYTES / MG_SECTOR) return MG_E_TOOSMALL;
    memset(t, 0, sizeof *t);
    t->start[1] = 32768;   t->size[1] = 131072;      /* FAT R36SBOOT, avviabile */
    t->start[2] = 163840;  t->size[2] = 1048576;     /* squashfs */
    t->start[4] = 1212416; t->size[4] = 1048576;     /* squashfs */
    t->start[3] = MG_SYS_SECTORS; t->size[3] = total_sectors - MG_SYS_SECTORS;   /* exFAT ZYPEROS: dati, fino a fine disco */
    return MG_OK;
}
/* script per "sfdisk --force DISPOSITIVO" (stdin). I tipi di p1/p2/p4 si leggono dal dump della sorgente (sfdisk -d); qui i predefiniti. */
static int mg_sfdisk_script(char *out, size_t n, const char *dev, ll total_sectors, const char *t1, const char *t2, const char *t4) {
    MgTable t;
    char d[64];
    if (mg_table(total_sectors, &t) != MG_OK || !mg_disk_of(dev, d, sizeof d) || strcmp(d, MG_DST_DEV) || strcmp(dev, d)) return -1;
    int r = snprintf(out, n,
        "label: dos\nlabel-id: 0x00000000\nunit: sectors\n\n"
        "%sp1 : start=%lld, size=%lld, type=%s, bootable\n"
        "%sp2 : start=%lld, size=%lld, type=%s\n"
        "%sp3 : start=%lld, size=%lld, type=7\n"
        "%sp4 : start=%lld, size=%lld, type=%s\n",
        dev, t.start[1], t.size[1], t1 ? t1 : "c", dev, t.start[2], t.size[2], t2 ? t2 : "83",
        dev, t.start[3], t.size[3], dev, t.start[4], t.size[4], t4 ? t4 : "83");
    return r > 0 && (size_t)r < n ? r : -1;
}

/* ---------- modello della selezione ---------- */
#define MG_MAXIT 96
#define MG_G_SYS 0
#define MG_G_SET 1
#define MG_G_DAT 2
typedef struct {
    char name[64];
    ll bytes;       /* dimensione dell'elemento (per i genitori: file sciolti, di solito 0) */
    int group;      /* MG_G_* */
    int parent;     /* -1 oppure indice del genitore (Roms) */
    int sel;        /* foglie: 0/1 */
} MgItem;
typedef struct {
    MgItem it[MG_MAXIT];
    int n;
    ll sys_files;   /* dimensione della cartella ZyperOS (misurata): con il Sistema si copia nella partizione dati, oltre al clone a blocchi */
} MgModel;

static int mg_add(MgModel *m, const char *name, ll bytes, int group, int parent, int sel) {
    if (m->n >= MG_MAXIT) return -1;
    MgItem *x = &m->it[m->n];
    snprintf(x->name, sizeof x->name, "%s", name);
    x->bytes = bytes < 0 ? 0 : bytes; x->group = group; x->parent = parent; x->sel = sel;
    return m->n++;
}
static int mg_nchildren(const MgModel *m, int i) {
    int c = 0;
    for (int k = 0; k < m->n; k++) if (m->it[k].parent == i) c++;
    return c;
}
/* 0 = niente, 1 = in parte, 2 = tutto */
static int mg_state(const MgModel *m, int i) {
    int nc = mg_nchildren(m, i);
    if (!nc) return m->it[i].sel ? 2 : 0;
    int on = 0;
    for (int k = 0; k < m->n; k++) if (m->it[k].parent == i && m->it[k].sel) on++;
    return on == 0 ? 0 : on == nc ? 2 : 1;
}
static void mg_toggle(MgModel *m, int i) {
    int nc = mg_nchildren(m, i);
    if (!nc) { m->it[i].sel ^= 1; return; }
    int to = mg_state(m, i) != 2;
    for (int k = 0; k < m->n; k++) if (m->it[k].parent == i) m->it[k].sel = to;
}
static ll mg_item_bytes(const MgModel *m, int i) {   /* quanto occupa quello che e' scelto di questo elemento */
    int nc = mg_nchildren(m, i);
    if (!nc) return m->it[i].sel ? m->it[i].bytes : 0;
    ll s = 0;
    for (int k = 0; k < m->n; k++) if (m->it[k].parent == i && m->it[k].sel) s += m->it[k].bytes;
    return s + (mg_state(m, i) == 2 ? m->it[i].bytes : 0);   /* i file sciolti seguono solo se si porta tutta la cartella */
}
static ll mg_item_total(const MgModel *m, int i) {   /* dimensione completa, scelta o no */
    ll s = m->it[i].bytes;
    for (int k = 0; k < m->n; k++) if (m->it[k].parent == i) s += m->it[k].bytes;
    return s;
}
static ll mg_group_bytes(const MgModel *m, int g) {
    ll s = 0;
    for (int i = 0; i < m->n; i++) if (m->it[i].group == g && m->it[i].parent < 0) s += mg_item_bytes(m, i);
    return s;
}
static int mg_any_selected(const MgModel *m) {
    for (int i = 0; i < m->n; i++) if (mg_item_bytes(m, i) > 0 || (m->it[i].sel && m->it[i].parent < 0 && !mg_nchildren(m, i))) return 1;
    return 0;
}
static int mg_sys_selected(const MgModel *m) {
    for (int i = 0; i < m->n; i++) if (m->it[i].group == MG_G_SYS && mg_state(m, i)) return 1;
    return 0;
}
static int mg_find(const MgModel *m, const char *name, int parent) {
    for (int i = 0; i < m->n; i++) if (m->it[i].parent == parent && !strcasecmp(m->it[i].name, name)) return i;
    return -1;
}

/* nome di cartella ammesso per la copia (verra' passato a cp via execv, ma comunque niente sorprese): non vuoto, senza '/', senza
 * caratteri di controllo, non "." o ".." */
static int mg_name_safe(const char *s) {
    if (!s || !*s || strlen(s) > 255 || !strcmp(s, ".") || !strcmp(s, "..")) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) if (*p == '/' || *p < 32 || *p == 127) return 0;
    return 1;
}

/* ---------- dipendenze ovvie ---------- */
/* sistemi che non partono senza i BIOS (cartella Bios) */
static int mg_needs_bios(const char *sys) {
    static const char *L[] = {"psx", "ps1", "playstation", "saturn", "segacd", "megacd", "dreamcast", "dc", "pcenginecd", "pcecd", "tg16cd", "neogeo", "3do", "fds", "atarist", NULL};
    for (int i = 0; L[i]; i++) if (!strcasecmp(sys, L[i])) return 1;
    return 0;
}
/* quanti sistemi scelti dentro Roms hanno bisogno dei BIOS che non si portano (Bios assente o non scelta). Riempie i primi nomi. */
typedef struct { int n_bios; char first[3][64]; int bios_present; int saves_off; int roms_sel; } MgWarn;
static void mg_warn(const MgModel *m, MgWarn *w) {
    memset(w, 0, sizeof *w);
    int roms = mg_find(m, "Roms", -1), bios = mg_find(m, "Bios", -1), saves = mg_find(m, "Saves", -1);
    w->bios_present = bios >= 0;
    int bios_on = bios >= 0 && mg_state(m, bios) == 2;
    w->roms_sel = roms >= 0 && mg_state(m, roms) != 0;
    w->saves_off = w->roms_sel && saves >= 0 && mg_state(m, saves) == 0;
    if (roms < 0 || bios_on) return;
    for (int k = 0; k < m->n; k++)
        if (m->it[k].parent == roms && m->it[k].sel && mg_needs_bios(m->it[k].name)) {
            if (w->n_bios < 3) snprintf(w->first[w->n_bios], 64, "%s", m->it[k].name);
            w->n_bios++;
        }
}

/* ---------- spazio e barra ---------- */
typedef struct {
    ll dst_bytes;        /* capacita' della scheda di destinazione */
    ll dst_data_free;    /* senza Sistema: spazio libero nella partizione ZYPEROS esistente (la scheda deve essere gia' pronta) */
    int dst_ready;       /* ha gia' una partizione ZYPEROS avviabile */
    ll src_bytes, src_used;
} MgCard;
/* spazio che exFAT tiene per se' (bitmap, FAT, tabella maiuscole) + un margine */
static ll mg_exfat_reserve(ll part_bytes) { return part_bytes / 100 + (32LL << 20); }

typedef struct {
    ll total;      /* quello che la barra rappresenta: tutta la scheda (con Sistema) o la sola partizione dati */
    ll sys, set, dat;   /* byte scelti per gruppo (sys = 1104 MiB se scelto) */
    ll reserve;    /* overhead del filesystem, non e' dei dati */
    ll free_b;     /* libero dopo la selezione (>= 0) */
    ll missing;    /* quanto manca (0 se ci sta) */
    int with_sys;
    float f_sys, f_set, f_dat, f_red;   /* frazioni della barra; f_red = pezzo che non ci sta, in fondo; somma <= 1 */
} MgBar;
static void mg_bar(const MgModel *m, const MgCard *c, MgBar *b) {
    memset(b, 0, sizeof *b);
    b->with_sys = mg_sys_selected(m);
    ll sys_files = b->with_sys ? m->sys_files : 0;   /* la cartella ZyperOS: sta nella partizione dati, si copia come file */
    b->sys = b->with_sys ? MG_SYS_BYTES + sys_files : 0;
    b->set = mg_group_bytes(m, MG_G_SET);
    b->dat = mg_group_bytes(m, MG_G_DAT);
    ll cap;   /* spazio disponibile per Impostazioni + Dati */
    if (b->with_sys) {
        b->total = c->dst_bytes;
        ll part = c->dst_bytes - MG_SYS_BYTES;
        b->reserve = part > 0 ? mg_exfat_reserve(part) : 0;
        cap = part - b->reserve;
    } else {
        b->total = c->dst_data_free > 0 ? c->dst_data_free : 0;
        cap = b->total;
    }
    if (cap < 0) cap = 0;
    ll need = b->set + b->dat + sys_files;
    b->missing = need > cap ? need - cap : 0;
    b->free_b = need > cap ? 0 : cap - need;
    if (b->total <= 0) return;
    double T = (double)b->total;
    ll dat_in = b->dat - (b->missing > b->dat ? b->dat : b->missing);       /* l'eccedenza si toglie prima dai Dati... */
    ll set_in = b->set - (b->missing > b->dat ? b->missing - b->dat : 0);   /* ...poi dalle Impostazioni */
    if (set_in < 0) set_in = 0;
    b->f_sys = (float)(b->sys / T);
    b->f_set = (float)(set_in / T);
    b->f_dat = (float)(dat_in / T);
    float used = b->f_sys + b->f_set + b->f_dat;
    float rest = 1.0f - used;
    b->f_red = b->missing ? (rest < 0 ? 0 : rest) : 0;   /* se manca spazio la barra e' piena: l'ultimo pezzo e' rosso */
    if (b->missing && b->f_red < 0.02f) {   /* sempre visibile: almeno il 2%, preso dai Dati */
        float t = 0.02f - b->f_red;
        b->f_red = 0.02f;
        b->f_dat = b->f_dat > t ? b->f_dat - t : 0;
    }
}
static int mg_can_next(const MgModel *m, const MgBar *b) { return mg_any_selected(m) && !b->missing; }

/* ---------- controlli prima di scrivere ---------- */
typedef struct {
    const char *dst_dev, *root_dev_cmdline;   /* "/dev/mmcblk1", riga di comando del kernel */
    ll src_sectors, dst_sectors;
    ll need_bytes;                             /* Impostazioni + Dati scelti */
    int with_sys;
    int dst_ready;
    int batt_pct, charging;                    /* batt_pct < 0 = sconosciuta */
} MgCheck;
static int mg_check(const MgCheck *c) {
    char d[64], r[64];
    if (!c->dst_dev || !*c->dst_dev || c->dst_sectors <= 0) return MG_E_NODEV;
    if (strcmp(c->dst_dev, MG_DST_DEV)) return MG_E_NAME;                          /* mai un nome diverso da quello dello slot 2 */
    if (!mg_disk_of(c->dst_dev, d, sizeof d) || strcmp(d, c->dst_dev)) return MG_E_NAME;   /* e' un disco intero, non una partizione */
    if (!strcmp(d, MG_SRC_DEV)) return MG_E_ISROOT;
    if (mg_root_disk(c->root_dev_cmdline, r, sizeof r) && !strcmp(r, d)) return MG_E_ISROOT;
    if (!c->root_dev_cmdline || !mg_root_disk(c->root_dev_cmdline, r, sizeof r)) return MG_E_ISROOT;   /* non si sa da dove si e' avviati: non si scrive */
    if (c->with_sys) {
        MgTable t;
        int rc = mg_table(c->dst_sectors, &t);
        if (rc) return rc;
        ll part = t.size[3] * MG_SECTOR;
        if (c->need_bytes > part - mg_exfat_reserve(part)) return MG_E_TOOSMALL;
    } else if (!c->dst_ready) return MG_E_NOTREADY;
    if (!c->charging && (c->batt_pct < 0 || c->batt_pct < MG_BATT_MIN)) return MG_E_BATTERY;
    return MG_OK;
}

/* ---------- avanzamento ---------- */
enum { MG_PH_CLONE = 0, MG_PH_COPY = 1, MG_PH_VERIFY = 2 };
/* riempimento di ogni segmento della barra (0..1 del segmento) a una data fase e frazione della fase */
typedef struct { float sys, set, dat; } MgFill;
static void mg_fill(int phase, float pf, ll sys, ll set, ll dat, MgFill *f) {
    if (pf < 0) pf = 0; if (pf > 1) pf = 1;
    f->sys = f->set = f->dat = 0;
    if (phase == MG_PH_CLONE) { f->sys = sys > 0 ? pf : 1; if (sys > 0) return; }   /* senza Sistema si parte dalla copia */
    else f->sys = 1;
    if (phase == MG_PH_VERIFY) { f->set = f->dat = 1; return; }
    ll tot = set + dat, done = phase == MG_PH_COPY ? (ll)(pf * (double)tot) : 0;   /* prima le Impostazioni, poi i Dati */
    f->set = set > 0 ? (done >= set ? 1.0f : (float)done / (float)set) : 1;
    f->dat = dat > 0 ? (done <= set ? 0.0f : (float)(done - set) / (float)dat) : (tot > 0 || phase == MG_PH_COPY ? 1.0f : 0.0f);
    if (phase == MG_PH_CLONE) { f->set = f->dat = 0; }
}
/* percentuale complessiva: clone e copia pesano in base ai byte, la verifica un 6% fisso */
static int mg_overall(int phase, float pf, ll sys, ll set, ll dat) {
    if (pf < 0) pf = 0; if (pf > 1) pf = 1;
    double w = (double)sys + (double)set + (double)dat;
    if (w <= 0) w = 1;
    double v = 0.06, base = 1.0 - v, done;
    if (phase == MG_PH_CLONE) done = pf * sys / w * base;
    else if (phase == MG_PH_COPY) done = (sys + pf * (set + dat)) / w * base;
    else done = base + pf * v;
    int p = (int)(done * 100 + 0.5);
    return p < 0 ? 0 : p > 100 ? 100 : p;
}

/* ---------- testo ---------- */
/* "812 MB", "2,3 GB" (comma=1) o "2.3 GB"; sempre 1 decimale per i GB */
static void mg_fmt_size(ll b, int comma, char *o, size_t n) {
    if (b < 0) b = 0;
    if (b < 1024) snprintf(o, n, "%lld B", b);
    else if (b < (1LL << 20)) snprintf(o, n, "%.0f KB", b / 1024.0);
    else if (b < (1LL << 30)) snprintf(o, n, "%.0f MB", b / 1048576.0);
    else snprintf(o, n, "%.1f GB", b / 1073741824.0);
    if (comma) for (char *p = o; *p; p++) if (*p == '.') *p = ',';
}

#endif

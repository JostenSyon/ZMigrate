/* Prove della logica di ZMigrate. Nessun dispositivo: solo numeri e stringhe. Compilare con ASan/UBSan (run_tests.sh). */
#define _GNU_SOURCE
#include <assert.h>
#include <math.h>
#include "../ui/migrate_logic.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FALLITO riga %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define GB(x) ((ll)((x) * 1073741824.0))
#define MB(x) ((ll)((x) * 1048576.0))
#define CMD "console=ttyS2 root=/dev/mmcblk0p2 rootwait ro"

static void demo_model(MgModel *m) {
    memset(m, 0, sizeof *m);
    mg_add(m, "Sistema", MG_SYS_BYTES, MG_G_SYS, -1, 1);
    mg_add(m, ".userdata", MB(400), MG_G_SET, -1, 1);
    int roms = mg_add(m, "Roms", 0, MG_G_DAT, -1, 0);
    mg_add(m, "GBA", GB(1.0), MG_G_DAT, roms, 0);
    mg_add(m, "PSX", GB(8.0), MG_G_DAT, roms, 0);
    mg_add(m, "Ports", GB(0.5), MG_G_DAT, roms, 0);
    mg_add(m, "Bios", MB(300), MG_G_DAT, -1, 0);
    mg_add(m, "Saves", MB(20), MG_G_DAT, -1, 0);
}

static void t_names(void) {
    char o[64];
    CHECK(mg_disk_of("/dev/mmcblk0p2", o, sizeof o) && !strcmp(o, "/dev/mmcblk0"));
    CHECK(mg_disk_of("/dev/mmcblk1", o, sizeof o) && !strcmp(o, "/dev/mmcblk1"));
    CHECK(mg_disk_of("/dev/mmcblk10p12", o, sizeof o) && !strcmp(o, "/dev/mmcblk10"));
    CHECK(mg_disk_of("/dev/sda1", o, sizeof o) && !strcmp(o, "/dev/sda"));
    CHECK(mg_disk_of("/dev/nvme0n1p3", o, sizeof o) && !strcmp(o, "/dev/nvme0n1"));
    CHECK(!mg_disk_of("/dev/../etc/passwd", o, sizeof o));
    CHECK(!mg_disk_of("/dev/mmcblk1; rm", o, sizeof o));
    CHECK(!mg_disk_of("mmcblk1", o, sizeof o));
    CHECK(!mg_disk_of(NULL, o, sizeof o));
    CHECK(mg_root_disk(CMD, o, sizeof o) && !strcmp(o, "/dev/mmcblk0"));
    CHECK(mg_root_disk("root=/dev/mmcblk0p2", o, sizeof o));
    CHECK(!mg_root_disk("console=x noroot=/dev/mmcblk0p2", o, sizeof o));
    CHECK(!mg_root_disk("quiet", o, sizeof o));
    CHECK(!mg_root_disk(NULL, o, sizeof o));
    CHECK(mg_recheck("/dev/mmcblk1", 1000, "/dev/mmcblk1", 1000) == MG_OK);
    CHECK(mg_recheck("/dev/mmcblk1", 1000, "/dev/mmcblk1", 1001) == MG_E_CHANGED);
    CHECK(mg_recheck("/dev/mmcblk1", 1000, "/dev/mmcblk0", 1000) == MG_E_CHANGED);
    CHECK(mg_recheck("/dev/mmcblk1", 0, "/dev/mmcblk1", 0) == MG_E_CHANGED);
    CHECK(mg_name_safe("Roms") && mg_name_safe("PS Vita") && mg_name_safe(".userdata"));
    CHECK(!mg_name_safe("") && !mg_name_safe("..") && !mg_name_safe("a/b") && !mg_name_safe("a\nb") && !mg_name_safe(NULL));
}

static void t_table(void) {
    MgTable t;
    ll s64 = 125045424LL;   /* ~64 GB */
    CHECK(MG_SYS_BYTES == 1157627904LL);
    CHECK(mg_table(s64, &t) == MG_OK);
    CHECK(t.start[1] == 32768 && t.size[1] == 131072 && t.start[2] == 163840 && t.size[2] == 1048576);
    CHECK(t.start[4] == 1212416 && t.size[4] == 1048576 && t.start[3] == 2260992 && t.size[3] == s64 - 2260992);
    CHECK(t.start[4] + t.size[4] == t.start[3]);                    /* nessun buco ne' sovrapposizione */
    CHECK(t.start[2] + t.size[2] <= t.start[4] && t.start[1] + t.size[1] <= t.start[2]);
    CHECK(t.start[3] + t.size[3] == s64);                           /* p3 arriva a fine disco */
    CHECK(mg_table(0x1FFFFFFFFLL, &t) == MG_E_TOOBIG);              /* oltre 2 TiB */
    CHECK(mg_table(MG_SYS_SECTORS, &t) == MG_E_TOOSMALL);
    CHECK(mg_table(MG_SYS_SECTORS + 100, &t) == MG_E_TOOSMALL);
    char sc[1024];
    int n = mg_sfdisk_script(sc, sizeof sc, "/dev/mmcblk1", s64, NULL, NULL, NULL);
    CHECK(n > 0 && strstr(sc, "label-id: 0x00000000") && strstr(sc, "/dev/mmcblk1p3 : start=2260992, size=122784432, type=7"));
    CHECK(strstr(sc, "p1 : start=32768, size=131072, type=c, bootable"));
    CHECK(mg_sfdisk_script(sc, sizeof sc, "/dev/mmcblk0", s64, NULL, NULL, NULL) < 0);      /* mai la sorgente */
    CHECK(mg_sfdisk_script(sc, sizeof sc, "/dev/mmcblk1p1", s64, NULL, NULL, NULL) < 0);
    CHECK(mg_sfdisk_script(sc, 40, "/dev/mmcblk1", s64, NULL, NULL, NULL) < 0);             /* buffer troppo piccolo */
}

static void t_check(void) {
    MgCheck c = {"/dev/mmcblk1", CMD, 62333952LL, 250000000LL, GB(10), 1, 1, 80, 0};
    CHECK(mg_check(&c) == MG_OK);
    c.dst_sectors = c.src_sectors;      CHECK(mg_check(&c) == MG_OK);          /* 1.1.0: anche piu' piccola o uguale, se ci stanno i dati */
    c.dst_sectors = 7812500LL;          c.need_bytes = GB(1);   CHECK(mg_check(&c) == MG_OK);        /* 4 GB: sistema + 1 GB di dati ci stanno */
    c.need_bytes = GB(2.5); CHECK(mg_check(&c) == MG_OK);
    c.need_bytes = GB(2.7); CHECK(mg_check(&c) == MG_E_TOOSMALL);                                   /* ~2,7 GB: oltre la riserva */
    c.dst_sectors = 3906250LL;          c.need_bytes = GB(0.9); CHECK(mg_check(&c) == MG_E_TOOSMALL);   /* 2 GB: restano ~0,8 GB */
    c.need_bytes = GB(0.5); CHECK(mg_check(&c) == MG_OK);
    c.dst_sectors = MG_SYS_SECTORS + 100; c.need_bytes = 0; CHECK(mg_check(&c) == MG_E_TOOSMALL);   /* sistema da solo, niente partizione dati */
    c.dst_sectors = 250000000LL; c.need_bytes = GB(10);
    c.dst_dev = "/dev/mmcblk0";         CHECK(mg_check(&c) == MG_E_NAME);      c.dst_dev = "/dev/mmcblk1";
    c.dst_dev = "/dev/mmcblk1p3";       CHECK(mg_check(&c) == MG_E_NAME);      c.dst_dev = "/dev/mmcblk1";
    c.dst_dev = "";                     CHECK(mg_check(&c) == MG_E_NODEV);     c.dst_dev = "/dev/mmcblk1";
    c.dst_dev = NULL;                   CHECK(mg_check(&c) == MG_E_NODEV);     c.dst_dev = "/dev/mmcblk1";
    c.root_dev_cmdline = "root=/dev/mmcblk1p2"; CHECK(mg_check(&c) == MG_E_ISROOT);   /* si e' avviati dalla destinazione */
    c.root_dev_cmdline = "quiet";       CHECK(mg_check(&c) == MG_E_ISROOT);            /* root ignota: non si scrive */
    c.root_dev_cmdline = NULL;          CHECK(mg_check(&c) == MG_E_ISROOT);            c.root_dev_cmdline = CMD;
    c.need_bytes = GB(200);             CHECK(mg_check(&c) == MG_E_TOOSMALL);          c.need_bytes = GB(10);
    c.need_bytes = GB(118);             CHECK(mg_check(&c) == MG_E_TOOSMALL);          /* ci starebbe senza overhead: non basta */
    c.need_bytes = GB(10);
    c.charging = 0; c.batt_pct = 29;    CHECK(mg_check(&c) == MG_E_BATTERY);
    c.batt_pct = 30;                    CHECK(mg_check(&c) == MG_OK);
    c.batt_pct = -1;                    CHECK(mg_check(&c) == MG_E_BATTERY);           /* sconosciuta e non in carica */
    c.charging = 1; c.batt_pct = 5;     CHECK(mg_check(&c) == MG_OK);                  /* in carica: va bene anche scarica */
    c.dst_sectors = 5000000000LL;       CHECK(mg_check(&c) == MG_E_TOOBIG);            c.dst_sectors = 250000000LL;
    c.with_sys = 0; c.dst_ready = 0;    CHECK(mg_check(&c) == MG_E_NOTREADY);
    c.dst_ready = 1;                    CHECK(mg_check(&c) == MG_OK);
    c.dst_sectors = 100;                CHECK(mg_check(&c) == MG_OK);                  /* senza Sistema la taglia non conta (c'e' mg_bar) */
}

static void t_select(void) {
    MgModel m; demo_model(&m);
    int roms = mg_find(&m, "Roms", -1), psx = mg_find(&m, "PSX", roms), bios = mg_find(&m, "Bios", -1);
    CHECK(roms >= 0 && psx >= 0 && mg_find(&m, "psx", roms) == psx && mg_find(&m, "PSX", -1) < 0);
    CHECK(mg_state(&m, roms) == 0 && mg_group_bytes(&m, MG_G_DAT) == 0);
    mg_toggle(&m, psx);
    CHECK(mg_state(&m, roms) == 1 && mg_group_bytes(&m, MG_G_DAT) == GB(8.0));
    mg_toggle(&m, roms);                                 /* da "in parte" a tutto */
    CHECK(mg_state(&m, roms) == 2 && mg_group_bytes(&m, MG_G_DAT) == GB(9.5));
    mg_toggle(&m, roms);                                 /* da tutto a niente */
    CHECK(mg_state(&m, roms) == 0 && mg_group_bytes(&m, MG_G_DAT) == 0);
    mg_toggle(&m, bios);
    CHECK(mg_group_bytes(&m, MG_G_DAT) == MB(300) && mg_item_total(&m, roms) == GB(9.5));
    CHECK(mg_group_bytes(&m, MG_G_SET) == MB(400) && mg_group_bytes(&m, MG_G_SYS) == MG_SYS_BYTES);
    CHECK(mg_sys_selected(&m) && mg_any_selected(&m));
    MgModel e; memset(&e, 0, sizeof e); mg_add(&e, "x", 5, MG_G_DAT, -1, 0);
    CHECK(!mg_any_selected(&e) && !mg_sys_selected(&e));
    for (int i = 0; i < 100; i++) mg_add(&e, "y", 1, MG_G_DAT, -1, 0);
    CHECK(e.n == MG_MAXIT);                             /* oltre il limite non si scrive */
}

static void t_warn(void) {
    MgModel m; demo_model(&m);
    MgWarn w;
    int roms = mg_find(&m, "Roms", -1), psx = mg_find(&m, "PSX", roms), bios = mg_find(&m, "Bios", -1);
    mg_warn(&m, &w); CHECK(w.n_bios == 0 && !w.roms_sel && !w.saves_off);
    mg_toggle(&m, psx);
    mg_warn(&m, &w); CHECK(w.n_bios == 1 && !strcmp(w.first[0], "PSX") && w.saves_off && w.bios_present);
    mg_toggle(&m, mg_find(&m, "GBA", roms));            /* GBA non ha bisogno di BIOS qui */
    mg_warn(&m, &w); CHECK(w.n_bios == 1);
    mg_toggle(&m, bios);
    mg_warn(&m, &w); CHECK(w.n_bios == 0);
    CHECK(mg_needs_bios("PSX") && mg_needs_bios("dreamcast") && !mg_needs_bios("Ports") && !mg_needs_bios(""));
}

static int near(float a, float b) { return fabsf(a - b) < 0.0005f; }
static void t_bar(void) {
    MgModel m; demo_model(&m);
    int roms = mg_find(&m, "Roms", -1);
    MgCard c = {GB(116) + MG_SYS_BYTES, 0, 1, GB(58), GB(20)};
    MgBar b;
    mg_bar(&m, &c, &b);
    CHECK(b.with_sys && b.total == c.dst_bytes && b.missing == 0 && b.sys == MG_SYS_BYTES && b.set == MB(400));
    CHECK(b.reserve == mg_exfat_reserve(GB(116)));
    CHECK(near(b.f_sys + b.f_set + b.f_dat + b.f_red, (float)((double)(b.sys + b.set + b.dat) / b.total)) && b.f_red == 0);
    CHECK(b.free_b == GB(116) - b.reserve - MB(400) && mg_can_next(&m, &b));
    mg_toggle(&m, roms);                                /* + 9,5 GB */
    mg_bar(&m, &c, &b);
    CHECK(b.dat == GB(9.5) && b.missing == 0 && b.f_dat > 0.07f);
    /* 1.1.0: scheda piu' piccola della sorgente (16 GB contro 58 GB) ma con spazio per i dati scelti */
    MgCard sm = {GB(16), 0, 1, GB(58), GB(20)};
    mg_bar(&m, &sm, &b);
    CHECK(b.missing == 0 && mg_can_next(&m, &b) && b.free_b > 0);
    /* non ci sta: scheda piccola */
    MgCard s = {GB(8) + MG_SYS_BYTES, 0, 1, GB(4), GB(2)};
    mg_bar(&m, &s, &b);
    CHECK(b.missing > 0 && b.free_b == 0 && !mg_can_next(&m, &b));
    CHECK(b.f_red >= 0.02f && b.f_sys + b.f_set + b.f_dat + b.f_red <= 1.0001f && b.f_sys + b.f_set + b.f_dat + b.f_red >= 0.999f);
    CHECK(b.missing == GB(9.5) + MB(400) - (GB(8) - mg_exfat_reserve(GB(8))));
    /* quasi esatta: manca pochissimo, il rosso resta visibile */
    ll cap = GB(9.5) + MB(400) - 1000;   /* manca quasi niente */
    MgCard t = {cap + mg_exfat_reserve(cap) + MG_SYS_BYTES, 0, 1, GB(4), GB(2)};
    mg_bar(&m, &t, &b);
    CHECK(b.missing > 0 && b.missing < MB(500) && b.f_red >= 0.02f && b.f_red < 0.05f);
    /* senza Sistema: la barra e' la sola partizione dati esistente */
    mg_toggle(&m, 0);
    CHECK(!mg_sys_selected(&m));
    MgCard r = {GB(116) + MG_SYS_BYTES, GB(100), 1, GB(58), GB(20)};
    mg_bar(&m, &r, &b);
    CHECK(!b.with_sys && b.total == GB(100) && b.f_sys == 0 && b.missing == 0 && b.free_b == GB(100) - b.set - b.dat);
    MgCard z = {GB(116), 0, 0, GB(58), GB(20)};
    mg_bar(&m, &z, &b);
    CHECK(b.total == 0 && b.missing > 0 && !mg_can_next(&m, &b));   /* niente da dividere per zero */
    MgModel n; memset(&n, 0, sizeof n); mg_add(&n, "Roms", 0, MG_G_DAT, -1, 0);
    mg_bar(&n, &c, &b); CHECK(!mg_can_next(&n, &b));    /* niente di scelto: Avanti spento */
}

static void t_progress(void) {
    MgFill f;
    ll sys = MG_SYS_BYTES, set = MB(400), dat = GB(2);
    mg_fill(MG_PH_CLONE, 0.5f, sys, set, dat, &f);   CHECK(near(f.sys, 0.5f) && f.set == 0 && f.dat == 0);
    mg_fill(MG_PH_COPY, 0.0f, sys, set, dat, &f);    CHECK(f.sys == 1 && f.set == 0 && f.dat == 0);
    mg_fill(MG_PH_COPY, 0.5f, sys, set, dat, &f);    CHECK(f.sys == 1 && f.set == 1 && f.dat > 0.3f && f.dat < 0.7f);
    mg_fill(MG_PH_COPY, 1.0f, sys, set, dat, &f);    CHECK(f.sys == 1 && f.set == 1 && near(f.dat, 1));
    mg_fill(MG_PH_VERIFY, 0.3f, sys, set, dat, &f);  CHECK(f.sys == 1 && f.set == 1 && f.dat == 1);
    mg_fill(MG_PH_COPY, 0.05f, sys, set, dat, &f);   CHECK(f.set > 0 && f.set < 1 && f.dat == 0);   /* prima le Impostazioni */
    mg_fill(MG_PH_COPY, 2.0f, sys, set, dat, &f);    CHECK(near(f.dat, 1));                            /* fuori scala: si limita */
    mg_fill(MG_PH_COPY, 0.5f, 0, 0, dat, &f);        CHECK(f.sys == 1 && f.set == 1 && near(f.dat, 0.5f));
    mg_fill(MG_PH_CLONE, 0.5f, 0, set, dat, &f);     CHECK(f.sys == 1 && f.set == 0 && f.dat == 0);
    int p0 = mg_overall(MG_PH_CLONE, 0, sys, set, dat), p1 = mg_overall(MG_PH_CLONE, 1, sys, set, dat);
    int p2 = mg_overall(MG_PH_COPY, 0.5f, sys, set, dat), p3 = mg_overall(MG_PH_COPY, 1, sys, set, dat);
    int p4 = mg_overall(MG_PH_VERIFY, 0, sys, set, dat), p5 = mg_overall(MG_PH_VERIFY, 1, sys, set, dat);
    CHECK(p0 == 0 && p0 <= p1 && p1 <= p2 && p2 <= p3 && p3 <= p4 && p4 < p5 && p5 == 100 && p3 == 94);
    CHECK(mg_overall(MG_PH_COPY, 0.5f, 0, 0, 0) <= 100);
}

static void t_fmt(void) {
    char o[32];
    mg_fmt_size(MB(812), 1, o, sizeof o);       CHECK(!strcmp(o, "812 MB"));
    mg_fmt_size(GB(2.3), 1, o, sizeof o);       CHECK(!strcmp(o, "2,3 GB"));
    mg_fmt_size(GB(113.7), 0, o, sizeof o);     CHECK(!strcmp(o, "113.7 GB"));
    mg_fmt_size(500, 1, o, sizeof o);           CHECK(!strcmp(o, "500 B"));
    mg_fmt_size(-5, 1, o, sizeof o);            CHECK(!strcmp(o, "0 B"));
    mg_fmt_size(2048, 1, o, sizeof o);          CHECK(!strcmp(o, "2 KB"));
    mg_fmt_size(GB(5), 1, o, 4);                CHECK(strlen(o) == 3);   /* buffer corto: tronca, non sfora */
}

/* nessun test tocca un dispositivo: lo si garantisce qui, il codice di logica non apre nessun file */
int main(void) {
    t_names(); t_table(); t_check(); t_select(); t_warn(); t_bar(); t_progress(); t_fmt();
    if (fails) { fprintf(stderr, "%d controlli falliti\n", fails); return 1; }
    printf("test_logic: tutto ok\n");
    return 0;
}

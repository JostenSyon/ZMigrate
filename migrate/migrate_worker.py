#!/usr/bin/env python3
"""ZMigrate worker: tutto quello che tocca le schede. La schermata (migrate-ui) lo lancia e legge le righe che stampa.

    migrate_worker.py scan [--unmount]
    migrate_worker.py run --dst-sectors N --paths FILE [--sys 0|1] [--dry-run]
    migrate_worker.py captest --info
    migrate_worker.py captest --mode quick|full --dst-sectors N [--erase]   (prova della capacita': quick non distruttiva, full cancella tutto)
    migrate_worker.py captest --fix --real-bytes B --dst-sectors N --erase   (scheda con capacita' falsa: una sola partizione exFAT nella parte vera)

Regole (provate a mano sulla console, vedi README):
  - la sorgente /dev/mmcblk0 si LEGGE soltanto, mai scritta; l'unica destinazione ammessa e' /dev/mmcblk1;
  - prima di scrivere si rilegge nome e dimensione della destinazione e si confronta con quello che la schermata ha mostrato;
  - un "guardiano" smonta la destinazione se il sistema la rimonta mentre si clona;
  - --dry-run fa tutti i controlli e LEGGE davvero (clone e file) ma non scrive e non smonta niente.

Uscita (una riga per volta, sullo stdout):
  scan:  SCAN nome | SRC totale usato | BATT pct carica | DST presente settori parti usato ha_sistema | SYSFILES byte |
         ITEM gruppo genitore byte nome | END
  captest: TINFO settori nome | TSTART modo byte nome | TPH write|read|verify|restore | TP fatti totali |
         TRES ok|fake|bad dichiarati reali MBs_scrittura MBs_lettura errori | TFIX byte_della_partizione | DONE | ERR CODICE testo
  run:   PLAN byte_clone byte_copia | PH clone|copy|verify | P fatti totali nome | NOTE testo | DONE | ERR CODICE testo
"""
import hashlib
import os
import re
import subprocess
import sys
import threading
import time

SRC = "/dev/mmcblk0"
DST = "/dev/mmcblk1"
SD = "/mnt/SDCARD"
MNT = "/tmp/zmig-dst"
SECTOR = 512
SYS_SECTORS = 2260992                      # i primi settori = tutto il sistema (bootloader, p1 boot, p2 e p4 squashfs)
MIN_DATA = 64 << 20                          # pavimento della partizione dati; il resto dipende da cosa si copia
BATT_MIN = 30
SKIP_TOP = {"System Volume Information", "lost+found", ".Trash", ".Trashes", ".fseventsd", ".Spotlight-V100"}
LOG = os.path.join(os.path.dirname(os.path.abspath(__file__)), "migrate.log")   # sulla scheda, non in RAM: sopravvive al riavvio
LOG_MAX = 256 * 1024   # oltre, il vecchio diventa migrate.log.1
LOG_NAMES = ("migrate.log", "migrate.log.1")

_log = None


def out(*a):
    line = " ".join(str(x) for x in a)
    print(line, flush=True)
    if _log and not line.startswith(("P ", "TP ")):   # gli avanzamenti no: riempirebbero il file
        try:
            _log.write("%s %s\n" % (time.strftime("%H:%M:%S"), line))
            _log.flush()
            os.fsync(_log.fileno())   # leggibile anche se si spegne subito dopo
        except OSError:
            pass


class Fail(Exception):
    def __init__(self, code, msg):
        super().__init__(msg)
        self.code = code


def rd(path, default=""):
    try:
        with open(path) as f:
            return f.read().strip()
    except OSError:
        return default


def dev_sectors(dev):
    n = rd("/sys/class/block/%s/size" % os.path.basename(dev), "0")
    return int(n) if n.isdigit() else 0


def root_disk():
    m = re.search(r"(?:^|\s)root=(/dev/\S+)", rd("/proc/cmdline"))
    if not m:
        return None
    d = m.group(1)
    return re.sub(r"p\d+$", "", d) if "mmcblk" in d else re.sub(r"\d+$", "", d)


def battery():
    base = "/sys/class/power_supply/battery"
    cap = rd(base + "/capacity", "-1")
    st = rd(base + "/status", "")
    chg = 1 if st in ("Charging", "Full") else 0
    # su R36S lo status dice "Not charging" anche con il DC collegato: conta anche un alimentatore (Mains/USB) online
    try:
        for n in os.listdir("/sys/class/power_supply"):
            d = "/sys/class/power_supply/" + n
            if rd(d + "/type") in ("Mains", "USB") and rd(d + "/online") == "1":
                chg = 1
    except OSError:
        pass
    return (int(cap) if cap.lstrip("-").isdigit() else -1), chg


# ---------- montaggi ----------
def mounts_of(dev, pid="self"):
    """mount point dei volumi di 'dev' (anche le partizioni) nel namespace di pid ('1' = quello globale del sistema)"""
    res = []
    try:
        with open("/proc/%s/mountinfo" % pid) as f:
            for line in f:
                p = line.split()
                if "-" not in p:
                    continue
                i = p.index("-")
                src = p[i + 2] if len(p) > i + 2 else ""
                if src.startswith(dev):
                    res.append(p[4].replace("\\040", " "))
    except OSError:
        pass
    return res


_SETNS = ("import os,sys\n"
          "fd=os.open(sys.argv[1],os.O_RDONLY)\n"
          "os.setns(fd,os.CLONE_NEWNS)\n"
          "os.execvp('umount',['umount',sys.argv[2]])\n")


def namespaces():
    """un processo per ogni spazio di montaggio: {nome dello spazio: pid}. Il nostro e' "self".
    Un montaggio rimasto in uno spazio privato (per esempio quello di un server SSH) tiene occupata la scheda
    anche se dal sistema principale non si vede."""
    res = {}
    try:
        res[os.readlink("/proc/self/ns/mnt")] = "self"
    except OSError:
        res["self"] = "self"
    try:
        pids = sorted((n for n in os.listdir("/proc") if n.isdigit()), key=int)
    except OSError:
        pids = []
    for pid in pids:
        try:
            res.setdefault(os.readlink("/proc/%s/ns/mnt" % pid), pid)
        except OSError:
            pass
    return res


def dst_mounts():
    """[(pid, mount point)] di tutti i montaggi della destinazione, in ogni spazio; il montaggio del worker non conta"""
    return [(pid, mp) for pid in namespaces().values() for mp in mounts_of(DST, pid) if mp != MNT]


def unmount_dst():
    """smonta la destinazione ovunque sia montata"""
    for pid, mp in dst_mounts():
        if pid == "self":
            subprocess.run(["umount", mp], capture_output=True)
        else:
            subprocess.run([sys.executable, "-I", "-c", _SETNS, "/proc/%s/ns/mnt" % pid, mp], capture_output=True)


class Guardian(threading.Thread):
    """se la destinazione viene rimontata mentre si clona, la smonta di nuovo"""

    def __init__(self):
        super().__init__(daemon=True)
        self.stop = threading.Event()
        self.hits = 0

    def run(self):
        while not self.stop.is_set():
            try:   # un errore qui non deve spegnere la guardia a meta' lavoro
                if dst_mounts():
                    self.hits += 1
                    out("NOTE la scheda nello slot 2 e' stata rimontata: la smonto")
                    unmount_dst()
            except Exception as e:
                out("NOTE guardiano:", repr(e))
            self.stop.wait(0.4)


def free_dst(tries=20):
    """destinazione libera: smonta e ricontrolla per qualche secondo (il sistema puo' stare montandola o controllandola)"""
    for _ in range(tries):
        unmount_dst()
        if not dst_mounts():
            return
        time.sleep(0.5)
    left = dst_mounts()
    raise Fail("BUSY", "la scheda nello slot 2 resta montata: " + ", ".join("%s (processo %s)" % (mp, pid) for pid, mp in left[:3]))


def io_code(e):
    """errore di sistema -> codice: EIO/ENXIO/ENODEV = la scheda non risponde"""
    import errno
    n = getattr(e, "errno", None)
    return "CARD" if n in (errno.EIO, errno.ENXIO, errno.ENODEV, getattr(errno, "ENOMEDIUM", 123)) else "FULL" if n == errno.ENOSPC else "UNKNOWN"


# ---------- dimensioni ----------
def tree_size(path):
    total = 0
    stack = [path]
    while stack:
        d = stack.pop()
        try:
            with os.scandir(d) as it:
                for e in it:
                    try:
                        if e.is_dir(follow_symlinks=False):
                            stack.append(e.path)
                        elif e.is_file(follow_symlinks=False):
                            st = e.stat(follow_symlinks=False)
                            total += max(st.st_size, st.st_blocks * 512)   # a cluster, come lo conta la scheda
                    except OSError:
                        pass
        except OSError:
            pass
    return total


def loose_size(d):
    total = 0
    try:
        with os.scandir(d) as it:
            for e in it:
                try:
                    if e.is_file(follow_symlinks=False):
                        st = e.stat(follow_symlinks=False)
                        total += max(st.st_size, st.st_blocks * 512)
                except OSError:
                    pass
    except OSError:
        pass
    return total


# ---------- scan ----------
def scan(args):
    if "--unmount" in args:
        unmount_dst()
    sv = os.statvfs(SD)
    out("SRC", dev_sectors(SRC) * SECTOR, (sv.f_blocks - sv.f_bfree) * sv.f_frsize)
    pct, chg = battery()
    out("BATT", pct, chg)
    ds = dev_sectors(DST)
    if ds <= 0 or not os.path.exists(DST):
        out("DST 0 0 0 0 0")
    else:
        nums = [int(n[8:]) for n in os.listdir("/dev") if re.fullmatch(r"mmcblk1p\d+", n)]
        parts = len(nums)
        has_sys = 0
        used = 0
        free = 0

        def label(dev):
            try:
                return subprocess.run(["blkid", "-s", "LABEL", "-o", "value", dev], capture_output=True, text=True).stdout.strip()
            except OSError:
                return ""

        if parts and label(DST + "p3") == "ZYPEROS" and label(DST + "p1") == "R36SBOOT":
            has_sys = 1
        big = DST + "p3" if has_sys else DST + "p%d" % max(nums) if parts else DST   # su una scheda ZyperOS i dati stanno in p3 (p4 e' il sistema, pieno)
        mps = [mp for pid in ("1", "self") for mp in mounts_of(big, pid)]
        try:
            if mps:
                v = os.statvfs(mps[0])
                used = (v.f_blocks - v.f_bfree) * v.f_frsize
                free = v.f_bavail * v.f_frsize
            elif parts:
                os.makedirs(MNT, exist_ok=True)
                if subprocess.run(["mount", "-o", "ro", big, MNT], capture_output=True).returncode == 0:
                    v = os.statvfs(MNT)
                    used = (v.f_blocks - v.f_bfree) * v.f_frsize
                    free = v.f_bavail * v.f_frsize
                    subprocess.run(["umount", MNT], capture_output=True)
        except OSError:
            pass
        out("DST 1", ds, parts, used, has_sys, free, real_bytes_marked(ds))
    out("SCAN ZyperOS")
    out("SYSFILES", tree_size(os.path.join(SD, "ZyperOS")))
    out("ITEM 0 - 0 ZyperOS")
    out("SCAN .userdata")
    out("ITEM 1 - %d .userdata" % tree_size(os.path.join(SD, ".userdata")))
    for name in sorted(os.listdir(SD), key=str.lower):
        p = os.path.join(SD, name)
        if name in SKIP_TOP or name in ("ZyperOS", ".userdata") or name.startswith(".") or not os.path.isdir(p):
            continue
        out("SCAN", name)
        if name == "Roms":
            out("ITEM 2 - %d Roms" % loose_size(p))
            for sub in sorted(os.listdir(p), key=str.lower):
                sp = os.path.join(p, sub)
                if os.path.isdir(sp) and not sub.startswith("."):
                    out("SCAN", "Roms/" + sub)
                    out("ITEM 2 Roms %d %s" % (tree_size(sp), sub))
        else:
            out("ITEM 2 - %d %s" % (tree_size(p), name))
    out("END")


# ---------- run ----------
class Prog:
    def __init__(self):
        self.t = 0.0

    def emit(self, done, total, name, force=False):
        now = time.time()
        if force or now - self.t >= 0.25:
            self.t = now
            out("P", done, total, name)


def sfdisk_types():
    t = {1: "c", 2: "83", 4: "83"}
    r = subprocess.run(["sfdisk", "-d", SRC], capture_output=True, text=True)
    for line in r.stdout.splitlines():
        m = re.match(r"/dev/mmcblk0p(\d+)\s*:.*type=(\w+)", line)
        if m and int(m.group(1)) in t:
            t[int(m.group(1))] = m.group(2)
    return t


def sfdisk_script(total):
    t = sfdisk_types()
    return ("label: dos\nlabel-id: 0x00000000\nunit: sectors\n\n"
            "%sp1 : start=32768, size=131072, type=%s, bootable\n"
            "%sp2 : start=163840, size=1048576, type=%s\n"
            "%sp3 : start=%d, size=%d, type=7\n"
            "%sp4 : start=1212416, size=1048576, type=%s\n"
            % (DST, t[1], DST, t[2], DST, SYS_SECTORS, total - SYS_SECTORS, DST, t[4]))


def read_marker_block():
    try:
        fd = os.open(DST, os.O_RDONLY)
        try:
            return os.pread(fd, 512, 512)
        finally:
            os.close(fd)
    except OSError:
        return b""


def real_bytes_marked(dev_sec):
    """capacita' reale scritta da una prova completa (0 = nessuna): vale solo se la capacita' dichiarata e' la stessa"""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import captest as ct
    return ct.marker_decode(read_marker_block(), dev_sec * SECTOR)


def usable_sectors(dev_sec):
    r = real_bytes_marked(dev_sec) // SECTOR
    return r if 0 < r < dev_sec else dev_sec


def write_marker_block(block):
    fd = os.open(DST, os.O_WRONLY)
    try:
        os.pwrite(fd, block, 512)
        os.fsync(fd)
    finally:
        os.close(fd)


def checks(dst_sectors, need_bytes=0):
    root = root_disk()
    if DST == SRC or root == DST:
        raise Fail("ISROOT", "la destinazione e' il disco di sistema")
    if root != SRC:
        raise Fail("ISROOT", "il disco di avvio non e' %s (%s)" % (SRC, root))
    now = dev_sectors(DST)
    if now <= 0 or not os.path.exists(DST):
        raise Fail("NODEV", "nessuna scheda nello slot 2")
    if now != dst_sectors:
        raise Fail("CHANGED", "la scheda nello slot 2 non e' quella mostrata (%d != %d)" % (now, dst_sectors))
    use = usable_sectors(now)   # se la scheda e' stata provata e ha una capacita' falsa, conta solo la parte vera
    if use > 0xFFFFFFFF:
        raise Fail("TOOBIG", "oltre i 2 TiB")
    if use < SYS_SECTORS + MIN_DATA // SECTOR:
        raise Fail("TOOSMALL", "troppo piccola")
    part = (use - SYS_SECTORS) * SECTOR   # la partizione dati: tutto quello che avanza dopo il sistema
    if need_bytes > part - (part // 100 + (32 << 20)):   # stessa riserva exFAT dell'interfaccia (mg_exfat_reserve)
        raise Fail("TOOSMALL", "non ci stanno i dati scelti: servono %d MB, ce ne sono %d" % (need_bytes >> 20, (part - part // 100 - (32 << 20)) >> 20))
    pct, chg = battery()
    if pct >= 0 and pct < BATT_MIN and not chg:
        raise Fail("BATTERY", "batteria %d%%" % pct)


def read_paths(path):
    res = []
    with open(path) as f:
        for line in f:
            r = line.rstrip("\n")
            if not r:
                continue
            if r.startswith("/") or ".." in r.split("/"):
                raise Fail("USAGE", "percorso non valido: " + r)
            res.append(r)
    return res


def list_files(rels):
    """[(rel, is_dir, size)] nell'ordine di copia"""
    items = []
    for rel in rels:
        top = os.path.join(SD, rel)
        if not os.path.exists(top):
            continue
        if os.path.isdir(top):
            items.append((rel, True, 0))
            for d, dirs, files in os.walk(top):
                dirs.sort()
                for dn in dirs:
                    items.append((os.path.relpath(os.path.join(d, dn), SD), True, 0))
                for fn in sorted(files):
                    if fn in LOG_NAMES and os.path.realpath(d) == os.path.realpath(os.path.dirname(LOG)):   # il registro cresce mentre si copia: non va sulla scheda nuova
                        continue
                    fp = os.path.join(d, fn)
                    try:
                        st = os.stat(fp)
                    except OSError:
                        continue
                    items.append((os.path.relpath(fp, SD), False, st.st_size))
        else:
            items.append((rel, False, os.stat(top).st_size))
    return items


def is_sys(rel):
    return rel == "ZyperOS" or rel.startswith("ZyperOS/")


def weight(rel, size, full):
    """quanti byte pesa un file nella verifica: i file di ZyperOS sempre, gli altri solo con la verifica completa dei dati"""
    return size if (full or is_sys(rel)) else 0


def clone_piece(b, done):
    """pezzo di clone da confrontare: nel primo si saltano la tabella delle partizioni (settore 0 dopo i primi 446 byte, e' nuova)
    e il settore 1 (il blocco "scheda provata" appartiene alla scheda su cui sta, non si copia)"""
    return b[:446] + b[1024:] if done == 0 else b


def verify_dev(prog, total, clone_total, prints):
    """il sistema si controlla SEMPRE per intero, rileggendo solo la scheda nuova e confrontando le impronte del clone"""
    fb = os.open(DST, os.O_RDONLY)
    try:
        state = {"i": 0, "done": 0, "ok": True}

        def produce(put):
            done = 0
            while done < clone_total:
                n = min(4 << 20, clone_total - done)
                b = os.pread(fb, n, done)
                put((done, b))
                done += n

        def consume(item):
            done, b = item
            if hashlib.sha256(clone_piece(b, done)).digest() != prints[state["i"]]:
                state["ok"] = False
            state["i"] += 1
            prog.emit(done + len(b), total, "")

        fc.pipeline(produce, consume)
        return state["ok"] and state["i"] == len(prints)
    finally:
        os.close(fb)


RETRY_CODES = ("BUSY", "TABLE", "PART", "FORMAT", "MOUNT")   # possono essere passeggeri: si ricomincia una volta. Copia diversa o scheda che non risponde no


class Retry(Exception):
    pass


def run(args):
    """la migrazione; per un problema passeggero ricomincia da capo una volta sola, al secondo da' errore"""
    dst_sectors = int(args[args.index("--dst-sectors") + 1])
    usable = usable_sectors(dst_sectors) if os.path.exists(DST) else dst_sectors
    mark = (usable, read_marker_block() if usable != dst_sectors else b"")   # letto una volta: il clone copia il settore 1 della sorgente
    for attempt in (1, 2):
        try:
            return run_once(args, mark, attempt == 1)
        except Retry:
            time.sleep(3)


def run_once(args, mark, may_retry):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    global fc
    import fastcopy as fc
    dry = "--dry-run" in args
    sys_sel = args[args.index("--sys") + 1] == "1" if "--sys" in args else False
    dst_sectors = int(args[args.index("--dst-sectors") + 1])
    usable, mark_block = mark   # il clone copia anche il settore 1 della sorgente: dopo si rimette quello della destinazione
    rels = read_paths(args[args.index("--paths") + 1])
    guard = None
    mounted = False
    clone_prints = []
    try:
        checks(dst_sectors)
        files = list_files(rels)
        copy_total = sum(sz for _, d, sz in files if not d)
        clone_total = SYS_SECTORS * SECTOR if sys_sel else 0
        full = "--verify" in args and args[args.index("--verify") + 1] == "full"
        ver_total = clone_total + sum(weight(r, sz, full) for r, d, sz in files if not d)
        out("PLAN", clone_total, copy_total, ver_total)
        prog = Prog()
        if dry:
            out("NOTE dry-run: si legge, non si scrive e non si smonta niente")
        else:
            guard = Guardian()
            guard.start()
            free_dst()
            checks(dst_sectors, copy_total if sys_sel else 0)   # ricontrollo subito prima di scrivere (con il sistema: ci stanno i dati scelti?)
        if sys_sel:
            out("PH clone")
            fi = os.open(SRC, os.O_RDONLY)
            fo = None if dry else os.open(DST, os.O_WRONLY)   # niente O_CREAT/O_TRUNC: e' un dispositivo
            try:
                def read_src(put):
                    done = 0
                    while done < clone_total:
                        n = min(4 << 20, clone_total - done)
                        b = os.pread(fi, n, done)
                        if len(b) != n:
                            raise Fail("READ", "lettura corta della sorgente a %d" % done)
                        clone_prints.append(hashlib.sha256(clone_piece(b, done)).digest())
                        put((done, b))
                        done += n

                def write_dst(item):
                    done, b = item
                    if fo is not None and os.pwrite(fo, b, done) != len(b):
                        raise Fail("WRITE", "scrittura corta a %d" % done)
                    prog.emit(done + len(b), clone_total, "")

                fc.pipeline(read_src, write_dst)
                if fo is not None:
                    os.fsync(fo)
            finally:
                os.close(fi)
                if fo is not None:
                    os.close(fo)
            prog.emit(clone_total, clone_total, "", True)
            if not dry:
                unmount_dst()
                # la vecchia partizione dati (se c'era) ha ancora il suo file system: il sistema la rimonterebbe da solo appena
                # cambia la tabella e il formato fallirebbe ("busy"). Si cancella l'inizio prima, cosi' non c'e' niente da montare.
                try:
                    fz = os.open(DST, os.O_WRONLY)
                    try:
                        os.pwrite(fz, bytes(4 << 20), SYS_SECTORS * SECTOR)   # inizio della partizione dati (settore 2260992)
                        os.fsync(fz)
                    finally:
                        os.close(fz)
                except OSError:
                    pass
                r = subprocess.run(["sfdisk", "--force", DST], input=sfdisk_script(usable), capture_output=True, text=True)
                if r.returncode != 0:
                    raise Fail("TABLE", "sfdisk: " + (r.stderr or r.stdout).strip()[-200:])
                try:   # il blocco "scheda provata" appartiene alla scheda su cui sta: mai copiato dalla sorgente, e quello della destinazione resta
                    if mark_block:
                        write_marker_block(mark_block)
                    else:
                        import captest as _ct
                        if read_marker_block().startswith(_ct.MARK_MAGIC):   # arrivato dalla sorgente con il clone: si toglie (le altre schede non cambiano di un byte)
                            write_marker_block(bytes(512))
                except OSError:
                    pass
                subprocess.run(["blockdev", "--rereadpt", DST], capture_output=True)
                subprocess.run(["partx", "-u", DST], capture_output=True)
                for _ in range(60):
                    if os.path.exists(DST + "p3"):
                        break
                    time.sleep(0.25)
                else:
                    raise Fail("PART", "la partizione dati non compare")
                unmount_dst()
                for attempt in range(8):   # se il sistema ha comunque rimontato qualcosa, si smonta e si riprova
                    unmount_dst()
                    r = subprocess.run(["mkfs.exfat", "-L", "ZYPEROS", DST + "p3"], capture_output=True, text=True)
                    if r.returncode != 0 and dst_mounts():
                        out("NOTE ancora montata:", dst_mounts()[:3])
                    if r.returncode == 0:
                        break
                    out("NOTE mkfs riprovo:", (r.stderr or r.stdout).strip()[-80:])
                    time.sleep(1.0)
                else:
                    raise Fail("FORMAT", "mkfs.exfat: " + (r.stderr or r.stdout).strip()[-200:])
                unmount_dst()
        out("PH copy")
        if not dry:
            os.makedirs(MNT, exist_ok=True)
            r = subprocess.run(["mount", "-t", "exfat", "-o", "noatime", DST + "p3", MNT], capture_output=True, text=True)
            if r.returncode != 0:
                raise Fail("MOUNT", "mount: " + (r.stderr or r.stdout).strip()[-200:])
            mounted = True
            v = os.statvfs(MNT)
            if v.f_bavail * v.f_frsize < copy_total + (64 << 20):
                raise Fail("TOOSMALL", "non ci stanno i dati scelti")
        if not dry and any(r == "Roms" or r.startswith("Roms/") for r in rels):   # le cartelle dei sistemi servono al menu anche se vuote
            try:
                for sub in os.listdir(os.path.join(SD, "Roms")):
                    if os.path.isdir(os.path.join(SD, "Roms", sub)):
                        os.makedirs(os.path.join(MNT, "Roms", sub), exist_ok=True)
            except OSError:
                pass
        todo = []
        for rel, is_dir, size in files:
            if is_dir:
                if not dry:
                    os.makedirs(os.path.join(MNT, rel), exist_ok=True)
                continue
            todo.append((rel, os.path.join(SD, rel), os.path.join(MNT, rel)))
        copied = [0]

        def on_bytes(rel, n):
            copied[0] += n
            prog.emit(min(copied[0], copy_total), copy_total, "/".join(rel.split("/")[:2]) if rel.startswith("Roms/") else rel.split("/")[0])

        prints = fc.copy_tree(todo, lambda rel: full or is_sys(rel), on_bytes, write=not dry)
        prog.emit(copy_total, copy_total, "", True)
        out("PH verify")
        if not dry:
            subprocess.run(["sync"])
            try:
                with open("/proc/sys/vm/drop_caches", "w") as f:
                    f.write("3\n")   # cosi' si rilegge dalla scheda, non dalla memoria
            except OSError:
                pass
            vdone = 0
            if sys_sel:
                if not verify_dev(prog, ver_total, clone_total, clone_prints):
                    raise Fail("VERIFY", "verifica del sistema: la scheda nuova non e' uguale all'originale")
                vdone = clone_total
            bad = 0
            seen = [vdone]

            def tick(n):
                seen[0] += n
                prog.emit(min(seen[0], ver_total), ver_total, "")

            for rel, is_dir, size in files:   # sistema: sempre per intero. Dati: per intero, oppure dimensione + inizio e fine
                b = os.path.join(MNT, rel)
                try:
                    ok = os.path.isdir(b) if is_dir else fc.check_file(b, prints[rel], full or is_sys(rel), tick if full or is_sys(rel) else None)
                except OSError:
                    ok = False
                if not ok:
                    bad += 1
                    out("NOTE diverso:", rel)
            if bad:
                raise Fail("VERIFY", "verifica: %d elementi diversi" % bad)
            prog.emit(ver_total, ver_total, "", True)
        if mounted:
            subprocess.run(["sync"])
            subprocess.run(["umount", MNT], capture_output=True)
            mounted = False
        if guard:
            guard.stop.set()
            out("NOTE guardiano: %d rimontaggi fermati" % guard.hits)
            unmount_dst()
        subprocess.run(["blockdev", "--flushbufs", DST], capture_output=True)
        out("DONE")
    except Fail as e:
        if may_retry and e.code in RETRY_CODES:
            out("NOTE primo tentativo fallito (%s: %s): ricomincio una volta" % (e.code, e))
            out("RETRY", e.code)
            raise Retry()
        out("ERR", e.code, str(e))
        raise SystemExit(2)
    except Exception as e:   # qualunque altra cosa: errore (la sorgente non e' mai stata scritta)
        out("ERR", io_code(e), repr(e))
        raise SystemExit(2)
    finally:
        if guard:
            guard.stop.set()
        if mounted:   # uscita per errore: la destinazione non deve restare montata
            subprocess.run(["sync"])
            subprocess.run(["umount", MNT], capture_output=True)
            unmount_dst()


def test_checks(dst_sectors):
    root = root_disk()
    if DST == SRC or root == DST:
        raise Fail("ISROOT", "la destinazione e' il disco di sistema")
    if root != SRC:
        raise Fail("ISROOT", "il disco di avvio non e' %s (%s)" % (SRC, root))
    now = dev_sectors(DST)
    if now <= 0 or not os.path.exists(DST):
        raise Fail("NODEV", "nessuna scheda nello slot 2")
    if now != dst_sectors:
        raise Fail("CHANGED", "la scheda nello slot 2 non e' quella mostrata (%d != %d)" % (now, dst_sectors))
    pct, chg = battery()
    if pct >= 0 and pct < BATT_MIN and not chg:
        raise Fail("BATTERY", "batteria %d%%" % pct)


def fix_real(args):
    """scheda con capacita' falsa: una sola partizione exFAT che copre solo la parte vera (come f3fix); cancella tutto"""
    if "--erase" not in args:
        raise Fail("USAGE", "serve --erase")
    real = int(args[args.index("--real-bytes") + 1])
    dst_sectors = int(args[args.index("--dst-sectors") + 1])
    test_checks(dst_sectors)
    start = 2048
    size = ((real // SECTOR - start) // 2048 - 1) * 2048   # sempre un MiB di margine prima della fine vera
    if size < 65536:
        raise Fail("TOOSMALL", "la parte vera e' troppo piccola")
    guard = Guardian()
    guard.start()
    try:
        free_dst()
        out("TPH fix")
        script = "label: dos\nlabel-id: 0x00000000\nunit: sectors\n\n%sp1 : start=%d, size=%d, type=7\n" % (DST, start, size)
        r = subprocess.run(["sfdisk", "--force", DST], input=script, capture_output=True, text=True)
        if r.returncode != 0:
            raise Fail("TABLE", "sfdisk: " + (r.stderr or r.stdout).strip()[-200:])
        subprocess.run(["blockdev", "--rereadpt", DST], capture_output=True)
        subprocess.run(["partx", "-u", DST], capture_output=True)
        for _ in range(60):
            if os.path.exists(DST + "p1"):
                break
            time.sleep(0.25)
        else:
            raise Fail("PART", "la partizione non compare")
        for attempt in range(8):
            unmount_dst()
            r = subprocess.run(["mkfs.exfat", "-L", "CARD", DST + "p1"], capture_output=True, text=True)
            if r.returncode == 0:
                break
            time.sleep(1.0)
        else:
            raise Fail("FORMAT", "mkfs.exfat: " + (r.stderr or r.stdout).strip()[-200:])
        unmount_dst()
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import captest as ct
        try:
            write_marker_block(ct.marker_encode(dst_sectors * SECTOR, real, "full"))
        except OSError:
            pass
        subprocess.run(["blockdev", "--flushbufs", DST], capture_output=True)
        out("TFIX", size * SECTOR)
        out("DONE")
    except Fail as e:
        out("ERR", e.code, str(e))
        raise SystemExit(2)
    finally:
        guard.stop.set()


def mounted_at(dev, fstype, tmp):
    """cartella dove si legge la partizione: il montaggio che c'e' gia', altrimenti uno nostro in sola lettura"""
    m = mounts_of_dev(dev)
    if m:
        return m, False
    os.makedirs(tmp, exist_ok=True)
    r = subprocess.run(["mount", "-t", fstype, "-o", "ro", dev, tmp], capture_output=True, text=True)
    if r.returncode != 0:
        raise Fail("MOUNT", "non si legge %s" % dev)
    return tmp, True


def mounts_of_dev(dev):
    try:
        with open("/proc/mounts") as f:
            for line in f:
                p = line.split()
                if len(p) > 1 and p[0] == dev:
                    return p[1].replace("\\040", " ")
    except OSError:
        pass
    return ""


def system_check(args):
    """controllo del sistema contro la release: la scheda nello slot 2 se ha ZyperOS, altrimenti quella in uso. Solo letture."""
    here = os.path.dirname(os.path.abspath(__file__))
    sys.path.insert(0, here)
    import syscheck as sc
    mine = []
    try:
        target = "slot2" if "slot2" in args else "this"
        if target == "slot2":
            if not all(os.path.exists(DST + "p%d" % i) for i in (1, 2, 3)):
                raise Fail("NOZY", "sulla scheda nello slot 2 non c'e' ZyperOS")
            data, own = mounted_at(DST + "p3", "exfat", "/tmp/zmchk-data")
            if own:
                mine.append(data)
        if target == "this":
            data, dev = SD, SRC
            root = "p4" if "root=%sp4" % SRC in rd("/proc/cmdline", "") else "p2"
            roots, order = [SRC + root], ("b",) if root == "p4" else ("a",)
        else:
            dev = DST
            roots, order = [DST + "p2", DST + "p4"], ("a", "b")
        version = rd(os.path.join(data, "ZyperOS", "VERSION"), "").strip()
        if not re.fullmatch(r"[0-9][0-9A-Za-z.\-]*", version or ""):
            raise Fail("NOZY", "non trovo ZyperOS su questa scheda")
        out("TSTART sys", target, version)
        try:
            system, folder = sc.load_manifests(version, here)
        except (OSError, ValueError) as e:
            raise Fail("NOLIST", "manca l'elenco della versione %s (serve internet): %s" % (version, e))
        boot, own = mounted_at(dev + "p1", "vfat", "/tmp/zmchk-boot")
        if own:
            mine.append(boot)
        roots = [r for r in roots if os.path.exists(r)]
        boots = [os.path.join(boot, d) for d in order if os.path.isdir(os.path.join(boot, d))]
        out("TPH sys")
        last = [0.0]

        def prog(a, b):
            if time.time() - last[0] > 0.25:
                last[0] = time.time()
                out("TP", a, b)
        verdict, mods, bad = sc.check(roots, boots, data, system, folder, prog)
        out("TSYS", verdict, version, ",".join(mods) or "-", len(bad), "|".join(bad[:4]) or "-")
        out("DONE")
    except Fail as e:
        out("ERR", e.code, str(e))
        raise SystemExit(2)
    finally:
        for m in mine:
            subprocess.run(["umount", m], capture_output=True)


def bench_cmd(args):
    """prova di velocita': file temporaneo sulla scheda scelta (poi cancellato); senza file system solo lettura grezza"""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import bench as bn
    slot2 = "slot2" in args
    mine, guard = "", None
    last = [0.0]

    def prog(a, b):
        if a >= b or time.time() - last[0] > 0.25:
            last[0] = time.time()
            out("TP", a, b)

    def phase(p):
        out("TPH", p)
    try:
        out("TSTART bench", "slot2" if slot2 else "this")
        folder, raw = SD, ""
        if slot2:
            if not os.path.exists(DST) or dev_sectors(DST) <= 0:
                raise Fail("NODEV", "nessuna scheda nello slot 2")
            folder, raw = "", DST
            part = next((DST + p for p in ("p3", "p1") if os.path.exists(DST + p)), "")
            if part:
                folder = mounts_of_dev(part)
                if not folder:
                    tmp = "/tmp/zmbench"
                    os.makedirs(tmp, exist_ok=True)
                    if subprocess.run(["mount", "-o", "noatime", part, tmp], capture_output=True).returncode == 0:
                        folder = mine = tmp
        size = 0
        if folder:
            v = os.statvfs(folder)
            size = min(bn.SIZE, v.f_bavail * v.f_frsize - (64 << 20))
        if size >= (32 << 20):
            w, r = bn.file_bench(folder, size, phase, prog)
        elif raw:
            w, r = 0.0, bn.raw_read_bench(raw, min(bn.SIZE, dev_sectors(DST) * SECTOR), phase, prog)
        else:
            raise Fail("FULL", "non c'e' spazio per la prova")
        out("TBENCH %.1f %.1f" % (w, r))
        out("DONE")
    except Fail as e:
        out("ERR", e.code, str(e))
        raise SystemExit(2)
    except Exception as e:
        out("ERR", io_code(e), repr(e))
        raise SystemExit(2)
    finally:
        if mine:
            subprocess.run(["sync"])
            subprocess.run(["umount", mine], capture_output=True)


def captest(args):
    """prova della capacita' della scheda nello slot 2: quick (non distruttiva) o full (cancella tutto, richiede --erase)"""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # con -I la cartella dello script non e' nel percorso
    name = rd("/sys/block/%s/device/name" % os.path.basename(DST), "?").replace(" ", "_") or "?"
    if "--info" in args:
        ds = dev_sectors(DST)
        out("TINFO", ds if os.path.exists(DST) else 0, name, real_bytes_marked(ds) if ds > 0 else 0)
        return
    mode = args[args.index("--mode") + 1] if "--mode" in args else ""
    guard = None
    try:
        if "--fix" in args:
            fix_real(args)
            return
        if mode not in ("quick", "full"):
            raise Fail("USAGE", "modo non valido")
        if mode == "full" and "--erase" not in args:
            raise Fail("USAGE", "la prova completa cancella tutto: serve --erase")
        dst_sectors = int(args[args.index("--dst-sectors") + 1])
        test_checks(dst_sectors)
        guard = Guardian()
        guard.start()
        free_dst()
        import captest as ct
        claimed = dst_sectors * SECTOR
        out("TSTART", mode, claimed, name)
        last = [0.0]

        def emit(line):
            if line.startswith("TP "):   # al massimo 4 righe al secondo
                now = time.time()
                parts = line.split()
                if now - last[0] < 0.25 and parts[1] != parts[2]:
                    return
                last[0] = now
            out(line)

        dev = ct.FdDev(DST)
        try:
            res = ct.run_test(dev, claimed, mode, emit)
        finally:
            dev.close()
        if mode == "full" and res.verdict == "fake":   # solo per le schede false: quelle a posto non ricevono niente di piu' di quello che avevano
            try:
                write_marker_block(ct.marker_encode(claimed, res.real, "full"))
            except OSError:
                pass
        subprocess.run(["blockdev", "--flushbufs", DST], capture_output=True)
        out(res.line())
        out("DONE")
    except Fail as e:
        out("ERR", e.code, str(e))
        raise SystemExit(2)
    except Exception as e:
        out("ERR", io_code(e), repr(e))
        raise SystemExit(2)
    finally:
        if guard:
            guard.stop.set()


def cancel(*_):
    """B sulla schermata di una prova: si esce passando dai finally (file cancellati, blocchi rimessi, schede smontate)"""
    import signal
    signal.signal(signal.SIGTERM, signal.SIG_IGN)   # un secondo annulla non interrompe la pulizia
    raise Fail("CANCEL", "annullato")


def main():
    global _log
    try:
        if os.path.exists(LOG) and os.path.getsize(LOG) > LOG_MAX:
            os.replace(LOG, LOG + ".1")
        _log = open(LOG, "a")
    except OSError:
        _log = None
    import signal
    signal.signal(signal.SIGHUP, signal.SIG_IGN)
    if len(sys.argv) > 1 and (sys.argv[1] in ("syscheck", "bench") or (sys.argv[1] == "captest" and "--fix" not in sys.argv)):
        signal.signal(signal.SIGTERM, cancel)   # le prove si possono annullare; la migrazione no   # se la schermata si chiude, il lavoro non si interrompe a meta'
    if len(sys.argv) < 2 or sys.argv[1] not in ("scan", "run", "captest", "syscheck", "bench"):
        print(__doc__)
        return 1
    out("#", time.strftime("%Y-%m-%d %H:%M:%S"), " ".join(sys.argv[1:]))
    if sys.argv[1] == "scan":
        scan(sys.argv[2:])
    elif sys.argv[1] == "captest":
        captest(sys.argv[2:])
    elif sys.argv[1] == "syscheck":
        system_check(sys.argv[2:])
    elif sys.argv[1] == "bench":
        bench_cmd(sys.argv[2:])
    else:
        run(sys.argv[2:])
    return 0


if __name__ == "__main__":
    sys.exit(main())

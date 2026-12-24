#!/usr/bin/env python3
"""ZMigrate worker: tutto quello che tocca le schede. La schermata (migrate-ui) lo lancia e legge le righe che stampa.

    migrate_worker.py scan [--unmount]
    migrate_worker.py run --dst-sectors N --paths FILE [--sys 0|1] [--dry-run]

Regole (provate a mano sulla console, vedi README):
  - la sorgente /dev/mmcblk0 si LEGGE soltanto, mai scritta; l'unica destinazione ammessa e' /dev/mmcblk1;
  - prima di scrivere si rilegge nome e dimensione della destinazione e si confronta con quello che la schermata ha mostrato;
  - un "guardiano" smonta la destinazione se il sistema la rimonta mentre si clona;
  - --dry-run fa tutti i controlli e LEGGE davvero (clone e file) ma non scrive e non smonta niente.

Uscita (una riga per volta, sullo stdout):
  scan:  SCAN nome | SRC totale usato | BATT pct carica | DST presente settori parti usato ha_sistema | SYSFILES byte |
         ITEM gruppo genitore byte nome | END
  run:   PLAN byte_clone byte_copia | PH clone|copy|verify | P fatti totali nome | NOTE testo | DONE | ERR CODICE testo
"""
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
MIN_DATA = 256 << 20
BATT_MIN = 30
SKIP_TOP = {"System Volume Information", "lost+found", ".Trash", ".Trashes", ".fseventsd", ".Spotlight-V100"}
LOG = "/tmp/zmigrate.log"

_log = None


def out(*a):
    line = " ".join(str(x) for x in a)
    print(line, flush=True)
    if _log:
        _log.write(line + "\n")
        _log.flush()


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
    return (int(cap) if cap.lstrip("-").isdigit() else -1), (1 if st in ("Charging", "Full") else 0)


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
          "fd=os.open('/proc/1/ns/mnt',os.O_RDONLY)\n"
          "os.setns(fd,os.CLONE_NEWNS)\n"
          "os.execvp('umount',['umount',sys.argv[1]])\n")


def unmount_dst():
    """smonta la destinazione dal namespace globale (dove il servizio delle schede la monta da solo) e da questo; ignora il montaggio del worker"""
    left = 0
    for pid in ("1", "self"):
        for mp in mounts_of(DST, pid):
            if mp == MNT:
                continue
            if pid == "1":
                subprocess.run([sys.executable, "-I", "-c", _SETNS, mp], capture_output=True)
            else:
                subprocess.run(["umount", mp], capture_output=True)
            left += 1 if mp in mounts_of(DST, pid) else 0
    return left


class Guardian(threading.Thread):
    """se la destinazione viene rimontata mentre si clona, la smonta di nuovo"""

    def __init__(self):
        super().__init__(daemon=True)
        self.stop = threading.Event()
        self.hits = 0

    def run(self):
        while not self.stop.is_set():
            if any(mp != MNT for pid in ("1", "self") for mp in mounts_of(DST, pid)):
                self.hits += 1
                unmount_dst()
            self.stop.wait(0.4)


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

        def label(dev):
            try:
                return subprocess.run(["blkid", "-s", "LABEL", "-o", "value", dev], capture_output=True, text=True).stdout.strip()
            except OSError:
                return ""

        if parts and label(DST + "p3") == "ZYPEROS" and label(DST + "p1") == "R36SBOOT":
            has_sys = 1
        big = DST + "p%d" % max(nums) if parts else DST
        mps = [mp for pid in ("1", "self") for mp in mounts_of(big, pid)]
        try:
            if mps:
                v = os.statvfs(mps[0])
                used = (v.f_blocks - v.f_bfree) * v.f_frsize
            elif parts:
                os.makedirs(MNT, exist_ok=True)
                if subprocess.run(["mount", "-o", "ro", big, MNT], capture_output=True).returncode == 0:
                    v = os.statvfs(MNT)
                    used = (v.f_blocks - v.f_bfree) * v.f_frsize
                    subprocess.run(["umount", MNT], capture_output=True)
        except OSError:
            pass
        out("DST 1", ds, parts, used, has_sys)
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


def checks(dst_sectors):
    root = root_disk()
    src_s = dev_sectors(SRC)
    if DST == SRC or root == DST:
        raise Fail("ISROOT", "la destinazione e' il disco di sistema")
    if root != SRC:
        raise Fail("ISROOT", "il disco di avvio non e' %s (%s)" % (SRC, root))
    now = dev_sectors(DST)
    if now <= 0 or not os.path.exists(DST):
        raise Fail("NODEV", "nessuna scheda nello slot 2")
    if now != dst_sectors:
        raise Fail("CHANGED", "la scheda nello slot 2 non e' quella mostrata (%d != %d)" % (now, dst_sectors))
    if now <= src_s:
        raise Fail("NOTBIGGER", "la scheda nuova non e' piu' grande")
    if now > 0xFFFFFFFF:
        raise Fail("TOOBIG", "oltre i 2 TiB")
    if now < SYS_SECTORS + MIN_DATA // SECTOR:
        raise Fail("TOOSMALL", "troppo piccola")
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
                raise Fail("IO", "percorso non valido: " + r)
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
                    fp = os.path.join(d, fn)
                    try:
                        st = os.stat(fp)
                    except OSError:
                        continue
                    items.append((os.path.relpath(fp, SD), False, st.st_size))
        else:
            items.append((rel, False, os.stat(top).st_size))
    return items


def copy_file(src, dst, prog, base, total, name, dry):
    done = 0
    with open(src, "rb") as fi:
        fo = None if dry else open(dst, "wb")
        try:
            while True:
                b = fi.read(1 << 20)
                if not b:
                    break
                if fo:
                    fo.write(b)
                done += len(b)
                prog.emit(base + done, total, name)
        finally:
            if fo:
                fo.close()
    if not dry:
        st = os.stat(src)
        os.utime(dst, ns=(st.st_atime_ns, st.st_mtime_ns))
    return done


def is_sys(rel):
    return rel == "ZyperOS" or rel.startswith("ZyperOS/")


def weight(rel, size, full):
    """quanti byte pesa un file nella verifica: i file di ZyperOS sempre, gli altri solo con la verifica completa dei dati"""
    return size if (full or is_sys(rel)) else 0


def cmp_stream(a, b, size, prog, base, total, name):
    """confronto completo; ritorna (uguali, byte letti)"""
    done = 0
    with open(a, "rb") as fa, open(b, "rb") as fb:
        while done < size:
            n = min(1 << 20, size - done)
            if fa.read(n) != fb.read(n):
                return False, done
            done += n
            prog.emit(base + done, total, name)
    return True, done


def verify_one(a, b, size, full, prog, base, total):
    """ritorna (ok, byte contati nel progresso)"""
    name = ""
    if os.stat(b).st_size != size:
        return False, weight("", size, full)
    if full or size <= 131072:
        ok, n = cmp_stream(a, b, size, prog, base, total, name)
        return ok, size
    with open(a, "rb") as fa, open(b, "rb") as fb:   # il resto non scelto per il controllo completo: inizio e fine
        for off in (0, max(0, size - 65536)):
            fa.seek(off)
            fb.seek(off)
            if fa.read(65536) != fb.read(65536):
                return False, 131072
    return True, 131072


def verify_dev(prog, total, clone_total):
    """il sistema si controlla SEMPRE per intero: i primi settori della scheda nuova uguali a quelli della sorgente (salvo la tabella nel settore 0)"""
    fa = os.open(SRC, os.O_RDONLY)
    fb = os.open(DST, os.O_RDONLY)
    try:
        done = 0
        while done < clone_total:
            n = min(4 << 20, clone_total - done)
            a = os.pread(fa, n, done)
            b = os.pread(fb, n, done)
            if done == 0:   # settore 0: il codice di avvio (primi 446 byte) uguale, la tabella delle partizioni e' quella nuova
                if a[:446] != b[:446]:
                    return False
                a, b = a[512:], b[512:]
            if a != b:
                return False
            done += n
            prog.emit(done, total, "")
        return True
    finally:
        os.close(fa)
        os.close(fb)


def run(args):
    dry = "--dry-run" in args
    sys_sel = args[args.index("--sys") + 1] == "1" if "--sys" in args else False
    dst_sectors = int(args[args.index("--dst-sectors") + 1])
    rels = read_paths(args[args.index("--paths") + 1])
    guard = None
    mounted = False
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
            unmount_dst()
            if mounts_of(DST, "1") or [m for m in mounts_of(DST) if m != MNT]:
                raise Fail("IO", "la destinazione resta montata")
            checks(dst_sectors)   # ricontrollo subito prima di scrivere
        if sys_sel:
            out("PH clone")
            fi = os.open(SRC, os.O_RDONLY)
            fo = None if dry else os.open(DST, os.O_WRONLY)   # niente O_CREAT/O_TRUNC: e' un dispositivo
            try:
                done = 0
                while done < clone_total:
                    n = min(4 << 20, clone_total - done)
                    b = os.pread(fi, n, done)
                    if len(b) != n:
                        raise Fail("IO", "lettura corta della sorgente a %d" % done)
                    if fo is not None and os.pwrite(fo, b, done) != n:
                        raise Fail("IO", "scrittura corta a %d" % done)
                    done += n
                    prog.emit(done, clone_total, "")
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
                r = subprocess.run(["sfdisk", "--force", DST], input=sfdisk_script(dst_sectors), capture_output=True, text=True)
                if r.returncode != 0:
                    raise Fail("IO", "sfdisk: " + (r.stderr or r.stdout).strip()[-200:])
                subprocess.run(["blockdev", "--rereadpt", DST], capture_output=True)
                subprocess.run(["partx", "-u", DST], capture_output=True)
                for _ in range(60):
                    if os.path.exists(DST + "p3"):
                        break
                    time.sleep(0.25)
                else:
                    raise Fail("IO", "la partizione dati non compare")
                unmount_dst()
                for attempt in range(8):   # se il sistema ha comunque rimontato qualcosa, si smonta e si riprova
                    unmount_dst()
                    r = subprocess.run(["mkfs.exfat", "-L", "ZYPEROS", DST + "p3"], capture_output=True, text=True)
                    if r.returncode == 0:
                        break
                    out("NOTE mkfs riprovo:", (r.stderr or r.stdout).strip()[-80:])
                    time.sleep(1.0)
                else:
                    raise Fail("IO", "mkfs.exfat: " + (r.stderr or r.stdout).strip()[-200:])
                unmount_dst()
        out("PH copy")
        if not dry:
            os.makedirs(MNT, exist_ok=True)
            r = subprocess.run(["mount", "-t", "exfat", "-o", "noatime", DST + "p3", MNT], capture_output=True, text=True)
            if r.returncode != 0:
                raise Fail("IO", "mount: " + (r.stderr or r.stdout).strip()[-200:])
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
        done = 0
        for rel, is_dir, size in files:
            if is_dir:
                if not dry:
                    os.makedirs(os.path.join(MNT, rel), exist_ok=True)
                continue
            name = "/".join(rel.split("/")[:2]) if rel.startswith("Roms/") else rel.split("/")[0]
            done += copy_file(os.path.join(SD, rel), os.path.join(MNT, rel), prog, done, copy_total, name, dry)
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
                if not verify_dev(prog, ver_total, clone_total):
                    raise Fail("IO", "verifica del sistema: la scheda nuova non e' uguale all'originale")
                vdone = clone_total
            bad = 0
            for rel, is_dir, size in files:
                a = os.path.join(SD, rel)
                b = os.path.join(MNT, rel)
                if not full and not is_sys(rel):   # senza la verifica dei dati si controlla solo il sistema (veloce)
                    continue
                try:
                    if is_dir:
                        ok, n = os.path.isdir(b), 0
                    else:
                        ok, n = verify_one(a, b, size, full or is_sys(rel), prog, vdone, ver_total)
                except OSError:
                    ok, n = False, weight(rel, size, full)
                if not ok:
                    try:   # un file vivo (un registro, un log) puo' essere cambiato dopo la copia: non e' un errore della scheda
                        sa, sb = os.stat(a), os.stat(b)
                        live = sa.st_mtime_ns != sb.st_mtime_ns or sa.st_size != sb.st_size
                    except OSError:
                        live = False
                    if live and not is_sys(rel):
                        out("NOTE cambiato mentre si copiava, va bene:", rel)
                        ok = True
                if not ok:
                    bad += 1
                    out("NOTE diverso:", rel)
                vdone += 0 if is_dir else weight(rel, size, full)
                prog.emit(vdone, ver_total, "")
            if bad:
                raise Fail("IO", "verifica: %d elementi diversi" % bad)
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
        out("ERR", e.code, str(e))
        raise SystemExit(2)
    except Exception as e:   # qualunque altra cosa: errore (la sorgente non e' mai stata scritta)
        out("ERR IO", repr(e))
        raise SystemExit(2)
    finally:
        if guard:
            guard.stop.set()
        if mounted:   # uscita per errore: la destinazione non deve restare montata
            subprocess.run(["sync"])
            subprocess.run(["umount", MNT], capture_output=True)
            unmount_dst()


def main():
    global _log
    try:
        _log = open(LOG, "a")
    except OSError:
        _log = None
    import signal
    signal.signal(signal.SIGHUP, signal.SIG_IGN)   # se la schermata si chiude, il lavoro non si interrompe a meta'
    if len(sys.argv) < 2 or sys.argv[1] not in ("scan", "run"):
        print(__doc__)
        return 1
    out("#", time.strftime("%Y-%m-%d %H:%M:%S"), " ".join(sys.argv[1:]))
    if sys.argv[1] == "scan":
        scan(sys.argv[2:])
    else:
        run(sys.argv[2:])
    return 0


if __name__ == "__main__":
    sys.exit(main())

"""run() da capo a fondo con file al posto dei dispositivi e delle cartelle (mount, sfdisk e mkfs finti)."""
import contextlib
import io
import os
import sys
import tempfile
import types

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "migrate"))
import captest as ct
import fastcopy as fc
import migrate_worker as w

MB = 1 << 20
fails = 0


def check(c, msg):
    global fails
    if not c:
        fails += 1
        print("FALLITO:", msg)


class Guard:
    hits = 0
    stop = types.SimpleNamespace(set=lambda: None)

    def start(self):
        pass


def scenario(verify, damage=None, marker=False, mkfs_fail=0):
    d = tempfile.mkdtemp()
    w.SRC, w.DST, w.SD, w.MNT = d + "/src.img", d + "/dst.img", d + "/sd", d + "/mnt"
    w.SYS_SECTORS = 9 * MB // 512
    os.makedirs(w.SD + "/ZyperOS")
    os.makedirs(w.SD + "/Roms/GBA")
    os.makedirs(w.SD + "/Roms/Vuota")
    os.makedirs(w.MNT)
    files = {"ZyperOS/launch.sh": b"#!/bin/sh\n", "Roms/GBA/grande.gba": os.urandom(3 * MB + 123), "Roms/GBA/piccolo.srm": os.urandom(4000),
             "Roms/GBA/vuoto.txt": b""}
    for k, v in files.items():
        with open(os.path.join(w.SD, k), "wb") as f:
            f.write(v)
    src = bytearray(os.urandom(9 * MB))
    with open(w.SRC, "wb") as f:
        f.write(src)
    with open(w.DST, "wb") as f:
        f.truncate(64 * MB)
    open(w.DST + "p3", "wb").close()
    dev_sec = 64 * MB // 512
    block = ct.marker_encode(64 * MB, 40 * MB, "full")
    if marker:
        w.write_marker_block(block)
    with open(d + "/paths", "w") as f:
        f.write("ZyperOS\nRoms\n")
    w.checks = lambda *a, **k: None
    w.usable_sectors = lambda n: 40 * MB // 512 if marker else n
    w.Guardian = Guard
    w.free_dst = lambda *a: None
    w.unmount_dst = lambda: 0

    left = [mkfs_fail]

    def run_cmd(args, **k):
        if args[0] == "mkfs.exfat" and left[0] > 0:
            left[0] -= 1
            return types.SimpleNamespace(returncode=1, stdout="", stderr="Device or resource busy")
        if args == ["sync"] and damage:
            damage(w)
            run_cmd.done = True
        return types.SimpleNamespace(returncode=0, stdout="", stderr="")
    w.subprocess = types.SimpleNamespace(run=run_cmd)
    w.os.statvfs = lambda p: types.SimpleNamespace(f_bavail=1 << 30, f_frsize=4096)
    out, code = io.StringIO(), 0
    with contextlib.redirect_stdout(out):
        try:
            w.run(["--dst-sectors", str(dev_sec), "--paths", d + "/paths", "--sys", "1", "--verify", verify])
        except SystemExit as e:
            code = e.code
    return code, out.getvalue(), d, src, files, block


def flip(path, off):
    def f(w_):
        p = path(w_)
        with open(p, "r+b") as fh:
            fh.seek(off)
            b = fh.read(1)
            fh.seek(off)
            fh.write(bytes([b[0] ^ 1]))
    return f


for verify in ("full", "quick"):
    code, out, d, src, files, _ = scenario(verify)
    check(code == 0 and "\nDONE" in out, "%s: migrazione riuscita (%s)" % (verify, out[-300:]))
    for k, v in files.items():
        with open(os.path.join(d, "mnt", k), "rb") as f:
            check(f.read() == v, "%s: copiato uguale %s" % (verify, k))
    check(os.path.isdir(os.path.join(d, "mnt", "Roms", "Vuota")), "cartelle vuote ricreate")
    with open(d + "/dst.img", "rb") as f:
        got = f.read(9 * MB)
    check(got[:446] == src[:446] and got[1024:] == src[1024:], "%s: clone uguale" % verify)

dstf = lambda w_: w_.DST
big = lambda w_: w_.MNT + "/Roms/GBA/grande.gba"
for verify in ("full", "quick"):
    code, out = scenario(verify, flip(dstf, 5 * MB))[:2]
    check(code == 2 and "ERR VERIFY" in out, "%s: sistema rovinato scoperto" % verify)
    code, out = scenario(verify, flip(big, 10))[:2]
    check(code == 2 and "ERR VERIFY" in out, "%s: inizio di un file rovinato scoperto" % verify)
    code, out = scenario(verify, flip(big, 3 * MB + 100))[:2]
    check(code == 2 and "ERR VERIFY" in out, "%s: fine di un file rovinata scoperta" % verify)
code, out = scenario("full", flip(big, MB + 7))[:2]
check(code == 2, "completa: anche il centro di un file")
code, out = scenario("quick", flip(big, MB + 7))[:2]
check(code == 0, "rapida: il centro non si legge (come dichiarato)")

code, out, d, src, files, block = scenario("full", marker=True)
with open(d + "/dst.img", "rb") as f:
    f.seek(512)
    check(code == 0 and f.read(512) == block, "scheda con blocco: resta il suo, e la verifica passa (%s)" % out[-200:])


# secondo tentativo: un intoppo passeggero (8 formattazioni fallite = tutto il primo giro) non da' errore, due si'
w.time.sleep = lambda s: None
code, out = scenario("full", mkfs_fail=8)[:2]
check(code == 0 and "RETRY FORMAT" in out and "\nDONE" in out and "ERR " not in out, "un intoppo: ricomincia e finisce (%s)" % out[-300:])
code, out = scenario("full", mkfs_fail=16)[:2]
check(code == 2 and "ERR FORMAT" in out and out.count("RETRY") == 1, "due volte: errore, dopo un solo nuovo tentativo")
code, out = scenario("full", flip(dstf, 5 * MB))[:2]
check(code == 2 and "RETRY" not in out, "copia diversa: nessun nuovo tentativo")

# errori da una parte e dall'altra della coda
def boom(put):
    put(1)
    raise OSError(5, "letto male")


try:
    fc.pipeline(boom, lambda i: None)
    check(False, "errore di lettura perso")
except OSError:
    pass


def many(put):
    for i in range(1000):
        put(i)


def bad_write(i):
    raise ValueError("scritto male")


try:
    fc.pipeline(many, bad_write)
    check(False, "errore di scrittura perso")
except ValueError:
    pass

print("run: tutto ok" if not fails else "run: %d errori" % fails)
sys.exit(1 if fails else 0)

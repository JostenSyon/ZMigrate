#!/usr/bin/env python3
"""Prove del motore di captest.py su schede finte (nessun dispositivo vero)."""
import os
import random
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "migrate"))
import captest as ct

MB = 1 << 20


class Mem:
    """scheda vera: claimed == reale"""
    def __init__(self, real, claimed=None):
        self.real = real
        self.claimed = claimed or real
        self.d = bytearray(random.Random(7).randbytes(real))

    def pread(self, n, off):
        return bytes(self._r(n, off))

    def pwrite(self, data, off):
        self._w(data, off)
        return len(data)

    def sync(self):
        pass


class Wrap(Mem):
    """capacita' falsa che si avvolge: l'indirizzo e' modulo la capacita' vera"""
    def _r(self, n, off):
        out = bytearray()
        for i in range(0, n, ct.SECT):
            a = (off + i) % self.real
            out += self.d[a:a + ct.SECT]
        return out

    def _w(self, data, off):
        for i in range(0, len(data), ct.SECT):
            a = (off + i) % self.real
            self.d[a:a + ct.SECT] = data[i:i + ct.SECT]


class Dead(Mem):
    """capacita' falsa a zona morta: oltre il reale si scarta e si legge zero"""
    def _r(self, n, off):
        out = bytearray()
        for i in range(0, n, ct.SECT):
            a = off + i
            out += self.d[a:a + ct.SECT] if a + ct.SECT <= self.real else bytes(ct.SECT)
        return out

    def _w(self, data, off):
        for i in range(0, len(data), ct.SECT):
            a = off + i
            if a + ct.SECT <= self.real:
                self.d[a:a + ct.SECT] = data[i:i + ct.SECT]


class Good(Mem):
    def _r(self, n, off):
        return self.d[off:off + n]

    def _w(self, data, off):
        self.d[off:off + len(data)] = data


fails = 0


def check(c, msg):
    global fails
    if not c:
        fails += 1
        print("FALLITO:", msg)


def near(a, b, tol):
    return abs(a - b) <= tol


for mode in ("quick", "full"):
    # scheda buona
    g = Good(32 * MB)
    before = bytes(g.d)
    r = ct.run_test(g, 32 * MB, mode)
    check(r.verdict == "ok" and r.real == 32 * MB and r.bad == 0, "%s: scheda buona -> ok (%s)" % (mode, r.line()))
    if mode == "quick":
        check(bytes(g.d) == before, "quick: la scheda buona torna identica")
    else:
        check(bytes(g.d[:8 * MB]) == bytes(8 * MB), "full: l'inizio e' azzerato")
    # avvolgimento: dichiara 64 MiB, ha 16 MiB
    w = Wrap(16 * MB, 64 * MB)
    before = bytes(w.d)
    r = ct.run_test(w, 64 * MB, mode)
    check(r.verdict == "fake" and r.bad > 0, "%s: avvolgimento -> falsa (%s)" % (mode, r.line()))
    check(near(r.real, 16 * MB, 2 * MB), "%s: avvolgimento, reale ~16 MiB (%d)" % (mode, r.real))
    if mode == "quick":
        check(bytes(w.d) == before, "quick: la scheda con avvolgimento torna identica (ripristino in ordine inverso)")
    # zona morta
    z = Dead(16 * MB, 64 * MB)
    before = bytes(z.d)
    r = ct.run_test(z, 64 * MB, mode)
    check(r.verdict == "fake", "%s: zona morta -> falsa (%s)" % (mode, r.line()))
    check(near(r.real, 16 * MB, 2 * MB), "%s: zona morta, reale ~16 MiB (%d)" % (mode, r.real))
    if mode == "quick":
        check(bytes(z.d) == before, "quick: la scheda a zona morta torna identica")

# righe emesse e progressi
lines = []
ct.run_test(Good(8 * MB), 8 * MB, "quick", lines.append)
check(any(l.startswith("TPH write") for l in lines) and any(l.startswith("TP ") for l in lines) and lines.count("TPH restore") == 1, "righe TPH/TP emesse")
# blocco "scheda provata" nel settore 1
b = ct.marker_encode(50 * 1024 * MB, 16 * 1000 * MB, "full", "2026-12-25")
check(len(b) == 512 and b.startswith(b"ZMCARD1\n"), "blocco: 512 byte con firma")
check(ct.marker_decode(b, 50 * 1024 * MB) == 16 * 1000 * MB, "blocco: letto per la stessa scheda")
check(ct.marker_decode(b, 64 * 1000 * MB) == 0, "blocco: ignorato se la capacita' dichiarata cambia")
check(ct.marker_decode(bytes(512), 50 * 1024 * MB) == 0, "blocco: assente = 0 (schede normali invariate)")
check(ct.marker_decode(b"ZMCARD1\nclaimed=10\nreal=20\n" + bytes(400), 10) == 0, "blocco: reale oltre il dichiarato = ignorato")

# worker: capacita' utile da un file che fa da scheda
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "migrate"))
import tempfile
import migrate_worker as w
f = tempfile.NamedTemporaryFile(delete=False); f.truncate(64 * MB); f.close()
w.DST = f.name
dev_sec = 64 * MB // 512
check(w.usable_sectors(dev_sec) == dev_sec, "worker: senza blocco la scheda vale tutta (nessun cambiamento per le schede originali)")
w.write_marker_block(ct.marker_encode(64 * MB, 16 * MB, "full"))
check(w.usable_sectors(dev_sec) == 16 * MB // 512, "worker: con il blocco vale la parte vera")
check(w.usable_sectors(dev_sec * 2) == dev_sec * 2, "worker: con un'altra capacita' dichiarata il blocco non conta")
os.unlink(f.name)

# registro permanente: accanto al worker, senza righe di avanzamento, non copiato
import io, contextlib
d = tempfile.mkdtemp()
w.LOG = os.path.join(d, "migrate.log")
w._log = open(w.LOG, "a")
with contextlib.redirect_stdout(io.StringIO()):
    w.out("TRES ok 1 1 0 0 0"); w.out("TP 1 2"); w.out("P 1 2 x")
w._log.close(); w._log = None
txt = open(w.LOG).read()
check("TRES ok" in txt and "TP 1" not in txt and "P 1 2" not in txt, "registro: esito si', avanzamenti no")
w.SD = d
open(os.path.join(d, "a.txt"), "w").close()
check([r for r, isdir, _ in w.list_files(["."]) if "migrate.log" in r] == [], "registro: non copiato sulla scheda nuova")

# guardia sui montaggi e codici di errore
import errno
calls = []
state = {"left": 2}


def fake_mounts():
    state["left"] -= 1
    return [("7", "/media/x")] if state["left"] >= 0 else []


real_mounts, real_dst = w.mounts_of, w.dst_mounts
w.unmount_dst = lambda: calls.append(1)
w.dst_mounts = fake_mounts
w.time.sleep = lambda s: None
w.free_dst()
check(len(calls) > 1, "guardia: riprova finche' la scheda si libera")
w.dst_mounts = lambda: [("7", "/media/x")]
try:
    w.free_dst(3)
    check(False, "guardia: deve arrendersi")
except w.Fail as e:
    check(e.code == "BUSY" and "processo 7" in str(e), "guardia: codice BUSY con il processo")
w.dst_mounts = real_dst
w.namespaces = lambda: {"a": "self", "b": "279", "c": "900"}
w.mounts_of = lambda dev, pid="self": {"self": [w.MNT], "900": ["/mnt/SDCARD2"]}.get(pid, [])
check(w.dst_mounts() == [("900", "/mnt/SDCARD2")], "guardia: trova i montaggi negli altri spazi, non il proprio")
w.mounts_of = real_mounts
check(w.io_code(OSError(errno.EIO, "x")) == "CARD" and w.io_code(OSError(errno.ENOSPC, "x")) == "FULL" and w.io_code(ValueError()) == "UNKNOWN", "codici di errore")

# prova di velocita': il file temporaneo si cancella sempre
import bench as bn
d = tempfile.mkdtemp()
ph = []
wr, rd_ = bn.file_bench(d, 8 * MB, ph.append, lambda a, b: None)
check(wr > 0 and rd_ > 0 and ph == ["write", "read"] and os.listdir(d) == [], "velocita': misura e pulisce")

# prova veloce annullata o interrotta a meta': la scheda torna identica
class Mem:
    def __init__(self, n):
        self.d = bytearray(os.urandom(n))

    def pread(self, n, off):
        return bytes(self.d[off:off + n])

    def pwrite(self, b, off):
        self.d[off:off + len(b)] = b

    def sync(self):
        pass


for stop_at in ("TPH write", "TPH verify"):
    m = Mem(8 * MB)
    before = bytes(m.d)
    hit = [False, 0]

    def emit(line, stop_at=stop_at):
        if line == stop_at:
            hit[0] = True
        elif hit[0] and line.startswith("TP "):
            hit[1] += 1
            if hit[1] == 5:
                hit[0] = False
                raise KeyboardInterrupt()

    try:
        ct.quick(m, 8 * MB, emit)
        check(False, "annulla: non si e' fermata")
    except KeyboardInterrupt:
        pass
    check(bytes(m.d) == before, "annulla durante %s: blocchi originali rimessi" % stop_at)

print("captest: tutto ok" if not fails else "captest: %d errori" % fails)
sys.exit(1 if fails else 0)

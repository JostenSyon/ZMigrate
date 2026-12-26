#!/usr/bin/env python3
"""Prova della capacita' di una scheda (schede con capacita' falsa). Nessun accesso diretto ai dispositivi da qui dentro:
si lavora su un oggetto "dev" con pread/pwrite/sync, cosi' si prova sul Mac con una scheda finta (tests/test_captest.py).

  quick : non distruttivo. ~64 posizioni sparse (e sempre l'ultimo blocco): si salva l'originale, si scrive un disegno che
          dipende dalla posizione, si rilegge tutto (anche i blocchi scritti all'inizio: su una scheda falsa i dati "si avvolgono"
          e quelli vecchi cambiano) e si rimettono gli originali in ordine inverso.
  full  : distruttivo. Scrive e rilegge tutta la capacita'; alla fine azzera l'inizio (tabella delle partizioni).

Righe emesse con emit(testo): TPH write|read|restore, TP fatti totali, e alla fine il risultato lo restituisce run_test().
"""
import random
import struct
import time

SECT = 4096
MAGIC = b"ZMC1"
CHUNK = 1 << 20
HDR = struct.Struct("<4sQI")          # magic, posizione assoluta del settore, id della prova
HDR_LEN = HDR.size


def _base(seed):
    return random.Random(seed).randbytes(CHUNK)


def sector_bytes(base, pos, gen):
    """un settore da 4 KiB atteso alla posizione assoluta pos"""
    b = bytearray(base[(pos // SECT % (CHUNK // SECT)) * SECT:][:SECT])
    b[:HDR_LEN] = HDR.pack(MAGIC, pos, gen)
    return bytes(b)


def chunk_bytes(base, pos, n, gen):
    """n byte (multiplo di 4 KiB) a partire da pos (multiplo di 4 KiB)"""
    out = bytearray(n)
    for o in range(0, n, SECT):
        out[o:o + SECT] = sector_bytes(base, pos + o, gen)
    return bytes(out)


def parse_hdr(b, gen):
    """(posizione scritta, ok) se il settore ha l'intestazione di questa prova"""
    if len(b) < HDR_LEN:
        return None
    m, p, g = HDR.unpack(b[:HDR_LEN])
    return p if m == MAGIC and g == gen else None


# ---- blocco "scheda provata": nel settore 1 (tra la tabella MBR e la prima partizione, fuori da ogni file system) ----
MARK_OFF = 512
MARK_MAGIC = b"ZMCARD1\n"


def marker_encode(claimed, real, mode, when=None):
    """512 byte: firma + righe chiave=valore leggibili"""
    when = when or time.strftime("%Y-%m-%d")
    txt = MARK_MAGIC.decode() + "claimed=%d\nreal=%d\nmode=%s\nwhen=%s\n" % (claimed, real, mode, when)
    b = txt.encode()
    return b + bytes(512 - len(b))


def marker_decode(block, claimed):
    """capacita' reale in byte se il blocco e' valido e vale per questa scheda (stessa capacita' dichiarata); altrimenti 0"""
    if not block.startswith(MARK_MAGIC):
        return 0
    kv = {}
    for line in block[len(MARK_MAGIC):].split(b"\0")[0].decode("ascii", "ignore").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            kv[k.strip()] = v.strip()
    try:
        c, r = int(kv["claimed"]), int(kv["real"])
    except (KeyError, ValueError):
        return 0
    return r if c == claimed and 0 < r <= claimed else 0


class FdDev:
    """un dispositivo vero (o un file): O_DIRECT dove c'e', per leggere davvero dalla scheda e non dalla cache"""

    def __init__(self, path, write=True):
        import mmap
        import os
        self.os = os
        flags = os.O_RDWR if write else os.O_RDONLY
        try:
            self.fd = os.open(path, flags | getattr(os, "O_DIRECT", 0))
            self.direct = hasattr(os, "O_DIRECT")
        except OSError:
            self.fd = os.open(path, flags)
            self.direct = False
        self.mm = mmap.mmap(-1, CHUNK)    # buffer allineato (serve a O_DIRECT)

    def pread(self, n, off):
        buf = self.mm if n == CHUNK else None
        if buf is None:
            import mmap
            buf = mmap.mmap(-1, max(n, SECT))
        got = self.os.preadv(self.fd, [memoryview(buf)[:n]], off)
        return bytes(buf[:got])

    def pwrite(self, data, off):
        import mmap
        buf = mmap.mmap(-1, max(len(data), SECT))
        buf[:len(data)] = data
        return self.os.pwritev(self.fd, [memoryview(buf)[:len(data)]], off)

    def sync(self):
        self.os.fsync(self.fd)
        if not self.direct:
            try:
                self.os.posix_fadvise(self.fd, 0, 0, self.os.POSIX_FADV_DONTNEED)
            except (AttributeError, OSError):
                pass

    def close(self):
        self.os.close(self.fd)


class Result:
    def __init__(self):
        self.verdict = "ok"        # ok | fake | bad
        self.claimed = 0
        self.real = 0
        self.bad = 0
        self.wmbs = 0.0
        self.rmbs = 0.0
        self.note = ""

    def line(self):
        return "TRES %s %d %d %.1f %.1f %d" % (self.verdict, self.claimed, self.real, self.wmbs, self.rmbs, self.bad)


def _estimate(bad, claimed, gen, readback):
    """bad: lista di (pos, dati letti). Stima la capacita' reale.
    Avvolgimento: il settore in pos contiene il disegno scritto in un'altra posizione q -> capacita' ~ q - pos.
    Zona morta: i dati non tengono (o tornano a caso) -> capacita' ~ la prima posizione che non tiene."""
    wraps = []
    for pos, data in bad:
        q = parse_hdr(data, gen)
        if q is not None and q > pos:
            wraps.append(q - pos)
    if wraps:
        return min(wraps)
    return min(pos for pos, _ in bad)


def quick(dev, claimed, emit=lambda s: None, samples=64):
    r = Result()
    r.claimed = claimed
    gen = random.SystemRandom().randrange(1, 1 << 31)
    base = _base(gen)
    last = (claimed // SECT - 1) * SECT
    pos = sorted({min(last, (i * (claimed // samples)) // SECT * SECT) for i in range(samples)} | {last})
    total = len(pos)
    orig = []
    t0 = time.time()
    emit("TPH read")
    for i, p in enumerate(pos):
        orig.append(dev.pread(SECT, p))
        emit("TP %d %d" % (i + 1, total))
    written = 0
    bad = []
    try:
        emit("TPH write")
        for i, p in enumerate(pos):
            written = i + 1
            dev.pwrite(sector_bytes(base, p, gen), p)
            emit("TP %d %d" % (i + 1, total))
        dev.sync()
        r.wmbs = total * SECT / 1048576.0 / max(time.time() - t0, 1e-6)
        emit("TPH verify")
        for i, p in enumerate(pos):
            got = dev.pread(SECT, p)
            if got != sector_bytes(base, p, gen):
                bad.append((p, got))
            emit("TP %d %d" % (i + 1, total))
    finally:   # si rimette tutto quello che si e' toccato, in ordine inverso
        if written:
            try:
                emit("TPH restore")
            except Exception:
                pass
            for i in range(written - 1, -1, -1):
                dev.pwrite(orig[i], pos[i])
                try:
                    emit("TP %d %d" % (written - i, written))
                except Exception:
                    pass
            dev.sync()
    r.bad = len(bad)
    if bad:
        r.verdict = "fake"
        r.real = _estimate(bad, claimed, gen, None)
    else:
        r.real = claimed
    return r


def full(dev, claimed, emit=lambda s: None):
    r = Result()
    r.claimed = claimed
    gen = random.SystemRandom().randrange(1, 1 << 31)
    base = _base(gen)
    total = claimed // SECT * SECT
    emit("TPH write")
    t0 = time.time()
    done = 0
    while done < total:
        n = min(CHUNK, total - done)
        n = n // SECT * SECT
        if n <= 0:
            break
        dev.pwrite(chunk_bytes(base, done, n, gen), done)
        done += n
        emit("TP %d %d" % (done, total))
    dev.sync()
    r.wmbs = total / 1048576.0 / max(time.time() - t0, 1e-6)
    emit("TPH read")
    t0 = time.time()
    done = 0
    st = {"n": 0, "wrap": None, "hdr": False, "first": None, "last": None}   # statistiche degli errori (senza tenerli tutti in memoria)
    while done < total:
        n = min(CHUNK, total - done) // SECT * SECT
        if n <= 0:
            break
        try:
            got = dev.pread(n, done)
        except OSError:
            got = b""
        exp = chunk_bytes(base, done, n, gen)
        if got != exp:
            for o in range(0, n, SECT):
                g = got[o:o + SECT]
                if g != exp[o:o + SECT]:
                    pos = done + o
                    st["n"] += 1
                    if st["first"] is None:
                        st["first"] = pos
                    st["last"] = pos
                    q = parse_hdr(g, gen)
                    if q is not None:
                        st["hdr"] = True
                        if q > pos and (st["wrap"] is None or q - pos < st["wrap"]):
                            st["wrap"] = q - pos
        done += n
        emit("TP %d %d" % (done, total))
    r.rmbs = total / 1048576.0 / max(time.time() - t0, 1e-6)
    r.bad = st["n"]
    if st["n"]:
        span_ok = st["n"] >= 8 and st["last"] - st["first"] <= (st["n"] + 64) * SECT * 4
        r.verdict = "fake" if (st["hdr"] or span_ok) else "bad"
        r.real = (st["wrap"] if st["wrap"] else st["first"]) if r.verdict == "fake" else claimed
    else:
        r.real = claimed
    emit("TPH restore")   # in realta' qui si azzera l'inizio, cosi' la scheda risulta vuota
    dev.pwrite(bytes(8 << 20), 0)
    dev.sync()
    return r


def _looks_fake(bad, gen):
    """errori che sembrano capacita' falsa (avvolgimento o zona morta) e non qualche settore difettoso sparso"""
    if any(parse_hdr(d, gen) is not None for _, d in bad):
        return True
    poss = sorted(p for p, _ in bad)
    return len(poss) >= 8 and poss[-1] - poss[0] <= (len(poss) + 64) * SECT * 4


def run_test(dev, claimed, mode, emit=lambda s: None):
    return (full if mode == "full" else quick)(dev, claimed, emit)

"""Copia con lettura e scrittura in parallelo (le due schede sono dispositivi diversi) e impronte calcolate dalla sorgente:
la verifica poi rilegge solo la destinazione.

Impronta di un file: (byte copiati, sha256). Completa = tutto il file; rapida = i primi e gli ultimi 64 KiB
(i file fino a 128 KiB sono sempre interi)."""
import hashlib
import os
import queue
import threading

CHUNK = 1 << 20
EDGE = 65536
DEPTH = 16   # pezzi in coda: al massimo ~16 MiB di memoria


class Finger:
    def __init__(self, full):
        self.full = full
        self.n = 0
        self.h = hashlib.sha256()
        self.head = b""
        self.tail = b""

    def update(self, b):
        self.n += len(b)
        if self.full:
            self.h.update(b)
            return
        if len(self.head) < 2 * EDGE:
            self.head += b[:2 * EDGE - len(self.head)]
        self.tail = (self.tail + b[-EDGE:])[-EDGE:]

    def result(self):
        if not self.full:
            self.h.update(self.head if self.n <= 2 * EDGE else self.head[:EDGE] + self.tail)
        return self.n, self.h.digest()


def check_file(path, expected, full, tick=None):
    """la destinazione ha la stessa dimensione e la stessa impronta? (legge solo la destinazione)"""
    size, digest = expected
    if os.stat(path).st_size != size:
        return False
    f = Finger(full or size <= 2 * EDGE)
    with open(path, "rb", buffering=0) as fb:
        if f.full:
            while True:
                b = fb.read(CHUNK)
                if not b:
                    break
                f.update(b)
                if tick:
                    tick(len(b))
            return f.result() == expected
        head = fb.read(EDGE)
        fb.seek(size - EDGE)
        tail = fb.read(EDGE)
    return hashlib.sha256(head + tail).digest() == digest


class _Stop(Exception):
    pass


def pipeline(produce, consume):
    """produce(put) gira in un thread e riempie la coda; consume(elemento) gira qui. Un errore da una parte ferma l'altra."""
    q = queue.Queue(DEPTH)
    stop = threading.Event()
    end = object()
    errors = []

    def put(item):
        while not stop.is_set():
            try:
                q.put(item, timeout=0.2)
                return
            except queue.Full:
                pass
        raise _Stop()

    def reader():
        try:
            produce(put)
            put(end)
        except _Stop:
            pass
        except BaseException as e:   # passa a chi consuma
            errors.append(e)
            try:
                put(end)
            except _Stop:
                pass

    t = threading.Thread(target=reader, daemon=True)
    t.start()
    try:
        while True:
            item = q.get()
            if item is end:
                break
            consume(item)
    finally:
        stop.set()
        t.join(timeout=30)
    if errors:
        raise errors[0]


def copy_tree(items, full_for, on_bytes, write=True):
    """items: [(chiave, sorgente, destinazione)] di soli file. -> {chiave: impronta di quello che si e' letto}.
    full_for(chiave) dice se l'impronta e' completa; on_bytes(chiave, n) a ogni pezzo scritto."""
    prints = {}

    def produce(put):
        for key, src, dst in items:
            f = Finger(full_for(key))
            with open(src, "rb", buffering=0) as fi:
                st = os.fstat(fi.fileno())
                put(("open", key, dst))
                while True:
                    b = fi.read(CHUNK)
                    if not b:
                        break
                    f.update(b)
                    put(("data", key, b))
            put(("close", key, (dst, st, f.result())))

    out = [None]

    def consume(item):
        kind, key, v = item
        if kind == "open":
            out[0] = open(v, "wb") if write else None
        elif kind == "data":
            if out[0]:
                out[0].write(v)
            on_bytes(key, len(v))
        else:
            dst, st, res = v
            if out[0]:
                out[0].close()
                out[0] = None
                os.utime(dst, ns=(st.st_atime_ns, st.st_mtime_ns))
            prints[key] = res

    try:
        pipeline(produce, consume)
    finally:
        if out[0]:
            out[0].close()
    return prints

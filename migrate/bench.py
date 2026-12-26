"""Prova di velocita': scrive e rilegge un file temporaneo (poi lo cancella). Senza file system: solo lettura grezza del dispositivo."""
import mmap
import os
import time

SIZE = 256 << 20
CHUNK = 4 << 20
NAME = ".zmigrate-velocita.tmp"


def mbs(n, t):
    return n / 1048576.0 / t if t > 0 else 0.0


def file_bench(folder, size, emit, progress):
    """(MB/s scrittura, MB/s lettura). Il file si cancella sempre."""
    path = os.path.join(folder, NAME)
    buf = os.urandom(CHUNK)   # dati casuali: niente compressione del controller
    try:
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
        try:
            emit("write")
            t0, done = time.monotonic(), 0
            while done < size:
                done += os.write(fd, buf[:min(CHUNK, size - done)])
                os.fdatasync(fd) if hasattr(os, "fdatasync") else os.fsync(fd)
                progress(done, size)
            os.fsync(fd)
            w = mbs(done, time.monotonic() - t0)
        finally:
            os.close(fd)
        fd = os.open(path, os.O_RDONLY)
        try:
            if hasattr(os, "posix_fadvise"):
                os.posix_fadvise(fd, 0, 0, os.POSIX_FADV_DONTNEED)   # si rilegge dalla scheda, non dalla memoria
            emit("read")
            t0, done = time.monotonic(), 0
            while True:
                b = os.read(fd, CHUNK)
                if not b:
                    break
                done += len(b)
                progress(done, size)
            r = mbs(done, time.monotonic() - t0)
        finally:
            os.close(fd)
        return w, r
    finally:
        try:
            os.unlink(path)
        except OSError:
            pass


def raw_read_bench(dev, size, emit, progress):
    """lettura grezza (mai scritture): per le schede senza file system"""
    fd = os.open(dev, os.O_RDONLY | getattr(os, "O_DIRECT", 0))
    try:
        buf = mmap.mmap(-1, CHUNK)   # allineato, come vuole O_DIRECT
        emit("read")
        t0, done = time.monotonic(), 0
        while done < size:
            n = os.preadv(fd, [buf], done) if hasattr(os, "preadv") else len(os.pread(fd, CHUNK, done))
            if n <= 0:
                break
            done += n
            progress(done, size)
        return mbs(done, time.monotonic() - t0)
    finally:
        os.close(fd)

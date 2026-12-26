"""Controllo del sistema ZyperOS contro gli elenchi ufficiali della release (SHA-256). Solo letture.

esito: ok = identico | mod = identico a parte le modifiche riconosciute delle nostre app | bad = qualcosa e' diverso
"""
import hashlib
import os
import urllib.request

URL = "https://github.com/tarikbc/ZyperOS/releases/download/v%s/ZyperOS-r36s-%s.txt"
# righe aggiunte a launch.sh dalle nostre app: si riconoscono dal commento in fondo
MARKS = ((b"# zyperos boot.d", "boot"), (b"# Toolbox: Bluetooth", "bt"))


def parse_manifest(text):
    """righe "file sha size offset packed flag percorso" -> {percorso: (sha, size)}"""
    res = {}
    for line in text.splitlines():
        f = line.split(" ", 6)
        if len(f) == 7 and f[0] == "file":
            rel = f[6]
            if rel.startswith("/") or ".." in rel.split("/"):
                continue
            res[rel] = (f[1], int(f[2]))
    return res


def load_manifests(version, appdir):
    """(sistema, cartella) della versione: prima gli elenchi nell'app, poi quelli scaricati dalla release"""
    out = []
    for kind in ("system", "update"):
        path = os.path.join(appdir, "zy-r36s-%s-%s.txt" % (version, kind))
        if not os.path.exists(path):
            with urllib.request.urlopen(URL % (version, kind), timeout=30) as r:
                data = r.read(4 << 20)
            if not parse_manifest(data.decode("utf-8", "replace")):
                raise OSError("elenco vuoto")
            with open(path, "wb") as f:
                f.write(data)
        with open(path, encoding="utf-8", errors="replace") as f:
            out.append(parse_manifest(f.read()))
    return out[0], out[1]


def sha_of(path, size=None, tick=None):
    """sha256 di un file (o dei primi size byte di un dispositivo); '' se non si legge"""
    h = hashlib.sha256()
    left = size
    try:
        with open(path, "rb", buffering=0) as f:
            while left is None or left > 0:
                b = f.read(1 << 20 if left is None else min(left, 1 << 20))
                if not b:
                    break
                h.update(b)
                if left is not None:
                    left -= len(b)
                if tick:
                    tick(len(b))
    except OSError:
        return ""
    return h.hexdigest()


def classify_file(path, rel, want, tick=None):
    """('ok'|'mod'|'bad', etichetta della modifica)"""
    sha, size = want
    got = sha_of(path, None, tick)
    if got == sha:
        return "ok", ""
    if rel == "launch.sh" and got:
        with open(path, "rb") as f:
            lines = f.read().split(b"\n")
        keep, tags = [], []
        for ln in lines:
            tag = next((t for m, t in MARKS if ln.rstrip().endswith(m)), None)
            if tag:
                tags.append(tag)
            else:
                keep.append(ln)
        if tags and hashlib.sha256(b"\n".join(keep)).hexdigest() == sha:
            return "mod", "+".join(sorted(set(tags)))
    if got and sha_of(path + ".btorig") == sha:   # patch Bluetooth del Toolbox: l'originale e' conservato accanto
        return "mod", "bt"
    return "bad", ""


def check(roots, boots, data, system, folder, progress=None):
    """roots: [partizioni del sistema, prima quella in uso]; boots: [cartelle a/ b/]; data: radice della partizione dati
    -> (esito, modifiche, [file diversi])"""
    bad, mods = [], set()
    total = sum(v[1] for v in system.values()) + sum(v[1] for v in folder.values())
    done = [0]

    def tick(n):
        done[0] += n
        if progress:
            progress(min(done[0], total), total)

    if "root.squashfs" in system:
        sha, size = system["root.squashfs"]
        if not any(sha_of(r, size, tick) == sha for r in roots):
            bad.append("root.squashfs")
    boot_files = {k[5:]: v for k, v in system.items() if k.startswith("boot/")}
    if boot_files:
        first_bad = None
        for d in boots:
            wrong = [n for n, v in sorted(boot_files.items()) if sha_of(os.path.join(d, n), None, tick) != v[0]]
            if not wrong:
                first_bad = []
                break
            if first_bad is None:
                first_bad = wrong
        bad += first_bad if first_bad is not None else sorted(boot_files)
    for rel, want in sorted(folder.items()):
        if rel.startswith(".card/"):   # file messi nella radice della scheda (licenze): se mancano non e' un guasto
            p = os.path.join(data, rel[6:])
            if not os.path.isfile(p):
                continue
        else:
            p = os.path.join(data, "ZyperOS", rel)
        kind, tag = classify_file(p, rel, want, tick)
        if kind == "mod":
            mods.update(tag.split("+"))
        elif kind == "bad":
            bad.append(rel)
    return ("bad" if bad else "mod" if mods else "ok"), sorted(mods), bad

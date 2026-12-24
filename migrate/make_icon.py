#!/usr/bin/env python3
"""Icona di ZMigrate (migrazione della scheda SD): una micro SD con due frecce bianche parallele e opposte, pixel art 64x64 ingrandita
x4 = 256x256, sfondo trasparente, base appoggiata in basso. Solo libreria standard.
Uso: make_icon.py FILE.png [accent] [kraft|accent]   kraft = scheda di cartone (tema chiaro), accent = nel colore accent (tema scuro)
      accent = nome ZyperOS (lime, green, ...), "#rrggbb" oppure "auto" (quello di sistema)."""
import os, struct, sys, zlib

ACCENTS = {"lime": (190, 242, 60), "green": (94, 224, 138), "teal": (63, 212, 192), "blue": (116, 176, 255),
           "purple": (181, 155, 255), "pink": (255, 148, 200), "red": (255, 122, 112), "orange": (255, 160, 77),
           "yellow": (255, 216, 77), "silver": (211, 213, 207)}


def zyperos_accent():
    try:
        import sqlite3
        db = os.path.join(os.environ.get("USERDATA_PATH", ""), "zyperos.db")
        con = sqlite3.connect("file:%s?mode=ro" % db, uri=True, timeout=1)
        row = con.execute("SELECT value FROM settings WHERE key='look.accent'").fetchone()
        con.close()
        return row[0] if row else "lime"
    except Exception:
        return "lime"


def parse(a):
    if a == "auto":
        a = zyperos_accent()
    a = (a or "lime").strip().lower()
    if a in ACCENTS:
        return ACCENTS[a]
    if a.startswith("#") and len(a) == 7:
        try:
            return tuple(int(a[i:i + 2], 16) for i in (1, 3, 5))
        except ValueError:
            pass
    return ACCENTS["lime"]


def render(accent=(190, 242, 60), kraft=False):
    W=H=64; C=[[None]*W for _ in range(H)]
    INK=(62,46,34,255) if kraft else (20,22,32,255); GOLD=(184,88,58,255) if kraft else (222,184,72,255)
    mix=lambda c,t,a: tuple(int(c[i]*(1-a)+t[i]*a) for i in range(3))+(255,)
    def mask(x0,y0,w,h):
        m={}
        for r in range(h):
            f=r/h
            if f<0.60: x1=w
            elif f<0.69: x1=w-int((f-0.60)/0.09*w*0.13)
            else: x1=int(w*0.87)
            for c in range(x1):
                if (r==0 and (c<2 or c>=x1-2)) or (r==1 and (c<1 or c>=x1-1)): continue   # angoli in alto smussati, come la cartella
                if 0.25<=f<0.40 and c>=w-max(1,int(w*0.09)) : continue
                m[(x0+c,y0+r)]=1
        return m
    def card(x0,y0,w,h,base,cont,outline=True):
        m=mask(x0,y0,w,h); cells={}
        for (x,y) in m:
            f=(y-y0)/h
            col=mix(base,(255,255,255),0.22) if f<0.22 else base+(255,)
            if f>=0.86 and cont:
                k=(x-x0)*8//int(w*0.87)
                col=GOLD if k%2==0 and 0<k<8 else mix(base,(0,0,0),0.12)
            cells[(x,y)]=col
        return cells
    INKc=INK; WH=(248,248,242,255)
    big=card(13,11,38,50,(214,178,128) if kraft else accent,True)
    def outline(cells):
        o=set()
        for (x,y) in cells:
            for dx in(-1,0,1):
                for dy in(-1,0,1):
                    if (x+dx,y+dy) not in cells:o.add((x+dx,y+dy))
        return o
    inner={(x,y) for (x,y) in big if any((x+dx,y+dy) not in big for dx in (-1,0,1) for dy in (-1,0,1))}   # bordo di 2 pixel: uno fuori e uno dentro, cosi' l'ingombro resta quello di prima (base sulla riga 61)
    for (x,y) in outline(big): C[y][x]=INK
    for (x,y),c in big.items(): C[y][x]=INK if (x,y) in inner else c
    def harrow(cx,cy,d,L=22):
        ar=set()
        for t in range(L-6):
            for k in (-1,0,1): ar.add((cx+d*(t-(L-6)//2),cy+k))
        hx=cx+d*((L-6)//2)
        for j in range(0,6):
            for k in range(-j,j+1): ar.add((hx-d*j+d*3,cy+k)) if False else ar.add((hx+d*(5-j)-d*0,cy+k))
        ol=set()
        for (x,y) in ar:
            for ex in(-1,0,1):
                for ey in(-1,0,1):
                    if (x+ex,y+ey) not in ar: ol.add((x+ex,y+ey))
        for (x,y) in ol: C[y][x]=INK
        for (x,y) in ar: C[y][x]=WH
    harrow(30,27,1,23)
    harrow(30,39,-1,23)
    return C



def png(C, scale=4):
    h, w = len(C) * scale, len(C[0]) * scale
    raw = bytearray()
    for srow in C:
        raw += (b"\x00" + b"".join(bytes(c or (0, 0, 0, 0)) * scale for c in srow)) * scale
    def ch(t, d):
        b = struct.pack(">I", len(d)) + t + d
        return b + struct.pack(">I", zlib.crc32(t + d))
    return (b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + ch(b"IDAT", zlib.compress(bytes(raw), 6)) + ch(b"IEND", b""))


if __name__ == "__main__":
    if len(sys.argv) < 2: sys.exit(__doc__)
    accent = parse(sys.argv[2] if len(sys.argv) > 2 else "lime")
    kraft = len(sys.argv) > 3 and sys.argv[3] == "kraft"
    open(sys.argv[1], "wb").write(png(render(accent, kraft), 4))

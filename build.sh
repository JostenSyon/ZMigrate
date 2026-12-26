#!/bin/bash
# Builds dist/zmigrate-<version>.zip: the aarch64 program (compiled in Docker, Debian 12 like the console) + launcher + worker.
# Needs Docker running. Usage: ./build.sh
set -e
cd "$(dirname "$0")"
VER="$(head -1 migrate/version.txt | tr -d '\r ')"
IMG=zmigrate-build
docker build -q -t "$IMG" docker >/dev/null
mkdir -p build dist
docker run --rm -v "$PWD":/src:ro -v "$PWD/build":/out "$IMG" sh -c '
  gcc -std=gnu11 -O2 -Wall -Wno-unused-function -Wno-format-truncation -Wno-misleading-indentation -Iui -Iui/compat -I/usr/include/SDL2 \
    -o /out/migrate-ui ui/migrate_ui.c -lSDL2 -l:libSDL2_ttf-2.0.so.0 -lm && strip /out/migrate-ui'
python3 migrate/make_icon.py icon.png lime kraft
python3 - "$VER" <<'PY'
import sys, zipfile
ver = sys.argv[1]
out = f"dist/zmigrate-{ver}.zip"
files = [("ZMigrate.sh", "ZMigrate.sh", 0o755), ("build/migrate-ui", "zmigrate/migrate-ui", 0o755), ("icon.png", "zmigrate/icon.png", 0o644)]
for n in ("version.txt", "migrate_worker.py", "captest.py", "syscheck.py", "bench.py", "fastcopy.py", "zy-r36s-1.1.2-system.txt", "zy-r36s-1.1.2-update.txt", "zy_look.py", "make_icon.py"):
    files.append((f"migrate/{n}", f"zmigrate/{n}", 0o644))
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for src, dst, mode in files:
        i = zipfile.ZipInfo(dst, date_time=(2026, 1, 1, 0, 0, 0))
        i.external_attr = mode << 16
        i.compress_type = zipfile.ZIP_DEFLATED
        z.writestr(i, open(src, "rb").read())
print(out)
PY
shasum -a 256 "dist/zmigrate-$VER.zip"

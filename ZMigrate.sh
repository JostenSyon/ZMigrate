#!/bin/bash
# Migra scheda SD: passa tutto da una micro SD a una piu capiente (il lavoro lo fa migrate_worker.py).
HERE="$(cd "$(dirname "$0")" && pwd)"
D="$HERE/zmigrate"
if [ ! -d /mnt/SDCARD/ZyperOS ]; then
  printf "\033c\n  Migrate needs ZyperOS.\n" > /dev/tty1; sleep 3; printf "\033c" > /dev/tty1; exit 0
fi
chmod 755 "$D/migrate-ui" 2>/dev/null
L=""
[ -r /mnt/SDCARD/ZyperOS/portmaster/device.txt ] && L=$( . /mnt/SDCARD/ZyperOS/portmaster/device.txt > /dev/null 2>&1; printf '%s' "${PM_SDL_LINE:-}" )
printf '%s\n' "$L" > /tmp/gamecontrollerdb.txt
export SDL_GAMECONTROLLERCONFIG_FILE=/tmp/gamecontrollerdb.txt R36S_PAD=1 PYTHONDONTWRITEBYTECODE=1
eval "$(python3 "$D/zy_look.py" 2>/dev/null)"
# icona dello scaffale: tema di sistema chiaro = scheda di cartone, scuro = scheda nel colore accent
NAME="$(basename "$0" .sh)"
make_icon() {
  V=kraft; [ "${R36S_THEME_DEFAULT:-2}" = 1 ] && V=accent
  mkdir -p "$HERE/images" && python3 "$D/make_icon.py" "$HERE/images/$NAME-image.png" auto "$V" > /dev/null 2>&1 || true
}
make_icon
SDL_VIDEODRIVER=kmsdrm "$D/migrate-ui" "$D" < /dev/null > "$D/ui.log" 2>&1
make_icon
exit 0

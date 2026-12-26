#!/bin/bash
# Migra scheda SD: passa da una micro SD a un'altra, piu grande o piu piccola (il lavoro lo fa migrate_worker.py).
HERE="$(cd "$(dirname "$0")" && pwd)"
D="$HERE/zmigrate"
if [ ! -d /mnt/SDCARD/ZyperOS ]; then
  [ -w /dev/tty1 ] && { printf "\033c\n  Migrate needs ZyperOS.\n" > /dev/tty1; sleep 3; printf "\033c" > /dev/tty1; }   # la Brick non ha terminale
  exit 0
fi
chmod 755 "$D/migrate-ui" 2>/dev/null
L=""; PMN=""
if [ -r /mnt/SDCARD/ZyperOS/portmaster/device.txt ]; then
  L=$( . /mnt/SDCARD/ZyperOS/portmaster/device.txt > /dev/null 2>&1; printf '%s' "${PM_SDL_LINE:-}" )
  PMN=$( . /mnt/SDCARD/ZyperOS/portmaster/device.txt > /dev/null 2>&1; printf '%s' "${PM_NAME:-}" )
fi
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
# video: il driver lo sceglie ZyperOS per ogni console (pvrfb sulla Brick, kmsdrm sull'R36S); kmsdrm solo se nessuno l'ha impostato.
# Se SDL non parte (uscita 3) si prova con gli altri, poi con quello di default di SDL.
ZY_DRV="${SDL_VIDEODRIVER:-}"
CRASH="$D/crash.log"
TRIED=""
for DRV in "${SDL_VIDEODRIVER:-kmsdrm}" kmsdrm "-"; do
  case " $TRIED " in *" $DRV "*) continue ;; esac
  TRIED="$TRIED $DRV"
  if [ "$DRV" = "-" ]; then unset SDL_VIDEODRIVER; else export SDL_VIDEODRIVER="$DRV"; fi
  "$D/migrate-ui" "$D" < /dev/null > "$D/ui.log" 2>&1
  RC=$?
  [ "$RC" = 3 ] || break
done
# se si e' chiuso male scrive crash.log: si puo' mandare cosi', senza dati personali
if [ "$RC" != 0 ]; then
  [ -f "$CRASH" ] && mv -f "$CRASH" "$CRASH.1"
  {
    echo "ZMigrate crash report"
    echo "date: $(date '+%F %T')"
    echo "version: $(head -1 "$D/version.txt" 2>/dev/null)"
    echo "exit code: $RC$( [ "$RC" -gt 128 ] 2>/dev/null && echo " (signal $((RC - 128)): $(kill -l $((RC - 128)) 2>/dev/null))" )"
    echo "device: ${PMN:-unknown} ($(uname -m), kernel $(uname -r))"
    echo "video drivers tried:$TRIED (system said: '${ZY_DRV:-}')"
    echo "gamecontroller line: $( [ -s /tmp/gamecontrollerdb.txt ] && echo present || echo missing )"
    echo "--- missing libraries"
    if command -v ldd > /dev/null 2>&1; then ldd "$D/migrate-ui" 2>&1 | grep -i "not found" || echo none; else echo "(no ldd)"; fi
    echo "--- ui.log (last 40 lines)"
    tail -n 40 "$D/ui.log" 2>/dev/null
  } > "$CRASH" 2>&1
fi
make_icon
exit 0

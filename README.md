# ZMigrate

Migrate SD card app for ZyperOS (R36S): moves the whole system and data from the
boot micro SD (slot 1) to a bigger card in slot 2.

- `ui/` native SDL2 UI (C), `migrate/` worker and helpers (Python), `tests/` logic tests
- Build (aarch64): `gcc -std=gnu11 -O2 -Iui -I/usr/include/SDL2 -o migrate-ui ui/migrate_ui.c -lSDL2 -lSDL2_ttf -lm`
- Tests: `bash tests/run_tests.sh`
- Installed on the console in `/mnt/SDCARD/Roms/Ports/zmigrate/` with `ZMigrate.sh`

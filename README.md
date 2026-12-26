# ZMigrate

Migrate SD card app for ZyperOS (R36S): moves the whole system and your data from the boot micro SD (slot 1)
to another card in slot 2, bigger or smaller (the data you choose must fit). The old card is only read, never written.

How it works: clones the boot area and system partitions, creates the partition table, formats the data
partition (exFAT, label ZYPEROS), copies the files you choose and verifies them (system always; the rest
fully, or quickly if you turn "Full data check" off).

Before migrating you can test the new card (quick or full capacity test) and check the ZyperOS system against
the official release, from the "Test" button (Y) on the first page.

## Screenshots

<img src="docs/img/1-start.png" width="320" alt="Start">
<img src="docs/img/2-what-to-bring.png" width="320" alt="Choose what to bring">
<img src="docs/img/7-done.png" width="320" alt="Done">
<img src="docs/img/3-tests.png" width="320" alt="Card tests">
<img src="docs/img/4-fake-card.png" width="320" alt="Fake card">
<img src="docs/img/5-speed.png" width="320" alt="Speed test">
<img src="docs/img/6-system.png" width="320" alt="System check">

## Slot 2
Some cards work fine in slot 1 but are not detected in slot 2 (`mmc1: error -110`). If a card does not show up,
try another one. The log of every run is in `zmigrate/migrate.log` on the SD.

## Build
`./build.sh` (needs Docker): compiles the aarch64 program and writes `dist/zmigrate-<version>.zip`.
Logic tests: `bash tests/run_tests.sh`.

## Install
Unzip into the `Roms/Ports` folder of the SD: `ZMigrate.sh` and the `zmigrate/` folder.

## License
MIT

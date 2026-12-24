# ZMigrate

Migrate SD card app for ZyperOS (R36S): moves the whole system and your data from the boot micro SD (slot 1)
to a bigger card in slot 2. The old card is only read, never written.

How it works: clones the boot area and system partitions, creates the partition table, formats the data
partition (exFAT, label ZYPEROS), copies the files you choose and verifies them (system always; the rest
fully, or quickly if you turn "Full data check" off).

## Build
`./build.sh` (needs Docker): compiles the aarch64 program and writes `dist/zmigrate-<version>.zip`.
Logic tests: `bash tests/run_tests.sh`.

## Install
Unzip into the `Roms/Ports` folder of the SD: `ZMigrate.sh` and the `zmigrate/` folder.

## License
MIT

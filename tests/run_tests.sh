#!/bin/bash
# Prove della logica di ZMigrate sul Mac (ASan + UBSan). Nessun test tocca un dispositivo: lavorano solo su numeri e stringhe.
set -e
cd "$(dirname "$0")"
OUT="${TMPDIR:-/tmp}/migrate-test-bin"
gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined -fno-sanitize-recover=undefined test_logic.c -lm -o "$OUT"
"$OUT"
python3 test_captest.py
python3 test_syscheck.py
python3 test_run.py

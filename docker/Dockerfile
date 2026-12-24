# Ambiente di compilazione dell'interfaccia (ui/migrate_ui.c) per le console aarch64: stesso sistema di dArkOS
# (Debian 12, glibc 2.36, gcc 12, SDL2), cosi' il binario gira su dArkOS e su ZyperOS senza avere una console collegata.
# Uso: ./build.sh
FROM --platform=linux/arm64 debian:12-slim
RUN apt-get update \
 && apt-get install -y --no-install-recommends gcc libc6-dev libsdl2-dev libsdl2-ttf-2.0-0 libsdl2-image-2.0-0 binutils \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /src

#!/bin/sh
# HTTPS end to end on an emulated ESP32 (Espressif's QEMU), all in Docker: the real web server, TLS and
# certificates, checked by Python's ssl module (OpenSSL).   sh tests/qemu.sh [seconds of load, default 15]
# Emulated, a TLS handshake takes a different time than on a dongle; memory figures are close.
set -e
cd "$(dirname "$0")/.."
ESPHOME=ghcr.io/esphome/esphome:2026.11.2
W=${RIDEN_QEMU_DIR:-${TMPDIR:-/tmp}/riden-qemu}
mkdir -p "$W/config/tests" "$W/out"
docker build -q -t riden-qemu - >/dev/null <<'D'
FROM debian:trixie-slim
ADD --checksum=sha256:fbc3bffa9fa71192847969a627a584aabe2e86d85bed4902a096ff06c2b8a815 https://github.com/espressif/qemu/releases/download/esp-develop-9.2.2-20261109/qemu-xtensa-softmmu-esp_develop_9.2.2_20261109-x86_64-linux-gnu.tar.xz /q.tar.xz
RUN apt-get update -q && apt-get install -qy --no-install-recommends xz-utils python3 python3-cryptography libpixman-1-0 libgcrypt20 libsdl2-2.0-0 libslirp0 libglib2.0-0t64 && tar xJf /q.tar.xz -C /opt && rm -rf /q.tar.xz /var/lib/apt/lists/*
D
rm -rf "$W/config/components"
cp -r components "$W/config/"
cp tests/qemu.yaml "$W/config/tests/"
# A vendor's authority made for this test: the real one's key isn't here.
[ -f "$W/out/vendor.key" ] || docker run --rm --network none --user "$(id -u):$(id -g)" -v "$PWD":/src:ro -v "$W/out":/o riden-qemu \
  python3 -B /src/tools/dongle_ca.py --key /o/vendor.key --cert /o/vendor.pem create >/dev/null
cp "$W/out/vendor.pem" "$W/config/components/riden_web/dongle_ca_cert.pem"
# --entrypoint: the image's own one would install ESP-IDF again, into $W.
docker run --rm --entrypoint esphome -e PYTHONDONTWRITEBYTECODE=1 -v "$W/config":/config -v riden-build_idf-cache:/root/.cache/esphome \
  -v riden-qemu-build:/config/tests/.esphome "$ESPHOME" compile tests/qemu.yaml >"$W/out/build.log" 2>&1 ||
  { tail -40 "$W/out/build.log"; exit 1; }
docker run --rm --entrypoint sh -v riden-qemu-build:/b:ro -v "$W/out":/o "$ESPHOME" -c \
  "cp \$(find /b -name firmware.factory.bin | head -1) /o/factory.bin && cp \$(find /b -name firmware.ota.bin | head -1) /o/ota.bin && chown $(id -u):$(id -g) /o/factory.bin /o/ota.bin"
docker run --rm --user "$(id -u):$(id -g)" -v "$PWD":/src:ro -v "$W/out":/o riden-qemu python3 -B /src/tests/qemu_test.py /o "${1:-15}"

#!/bin/sh
# Tests the certificates the dongle makes, against OpenSSL, and tools/dongle_ca.py. In Docker: needs the
# mbedTLS headers.   sh tests/cert.sh
set -e
cd "$(dirname "$0")/.."
docker build -q -t riden-cert-test - >/dev/null <<'D'
FROM debian:trixie-slim
RUN apt-get update -q && apt-get install -qy --no-install-recommends g++ libmbedtls-dev openssl python3-cryptography && rm -rf /var/lib/apt/lists/*
D
docker run --rm --network none -e PYTHONDONTWRITEBYTECODE=1 -v "$PWD":/src:ro riden-cert-test sh -c 'mkdir /o && sh /src/tests/cert_inside.sh /src /o'

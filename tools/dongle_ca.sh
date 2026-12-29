#!/bin/sh
# tools/dongle_ca.py in Docker, so nothing has to be installed.   tools/dongle_ca.sh endorse 192.168.1.50
# Give IP addresses: names ending in .local don't resolve in the container.
set -e
cd "$(dirname "$0")/.."
KEYS=${RIDEN_KEYS:-$HOME/.config/riden}
docker build -q -t riden-dongle-ca - >/dev/null <<'D'
FROM debian:trixie-slim
RUN apt-get update -q && apt-get install -qy --no-install-recommends python3-cryptography && rm -rf /var/lib/apt/lists/*
D
[ -t 0 ] && T=-t || T=
exec docker run --rm -i $T --network host --user "$(id -u):$(id -g)" -e RIDEN_PASSWORD -v "$PWD":/src -v "$KEYS":/keys riden-dongle-ca \
  python3 -B /src/tools/dongle_ca.py --key /keys/dongle_ca.pem "$@"

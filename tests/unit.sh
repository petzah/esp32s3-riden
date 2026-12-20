#!/bin/sh
# Builds and runs the host unit tests (protocol, web API, REST API v1 + MCP).
#   sh tests/unit.sh
# test_integrations.cpp needs ArduinoJson: the single-header release of the version ESPHome's json
# component uses is downloaded once into tests/.deps/ and checked against its SHA-256.
set -e
cd "$(dirname "$0")/.."
ARDUINOJSON_VERSION=7.4.3
ARDUINOJSON_SHA256=ab5fbb8268b846b5f4bc5a5fee11bb2c96f7b8b846f5bef6540afb6a9cc76a5b
DEPS=tests/.deps
OUT=${TMPDIR:-/tmp}/riden-unit-tests
mkdir -p "$DEPS" "$OUT"
if [ ! -f "$DEPS/ArduinoJson.h" ]; then
  curl -sfL -o "$DEPS/ArduinoJson.h.part" \
    "https://github.com/bblanchon/ArduinoJson/releases/download/v$ARDUINOJSON_VERSION/ArduinoJson-v$ARDUINOJSON_VERSION.h"
  echo "$ARDUINOJSON_SHA256  $DEPS/ArduinoJson.h.part" | sha256sum -c --quiet
  mv "$DEPS/ArduinoJson.h.part" "$DEPS/ArduinoJson.h"
fi
CXX=${CXX:-g++}
$CXX -std=c++17 -Wall -Wextra -Icomponents/riden tests/test_protocol.cpp -o "$OUT/test_protocol"
$CXX -std=c++17 -Wall -Wextra tests/test_web_api.cpp -o "$OUT/test_web_api"
$CXX -std=c++17 -Wall -Wextra -I"$DEPS" tests/test_integrations.cpp -o "$OUT/test_integrations"
"$OUT/test_protocol"
"$OUT/test_web_api"
"$OUT/test_integrations"

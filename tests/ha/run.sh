#!/bin/sh
# A throwaway Home Assistant (Docker) with the simulated dongle and PSU.
#
#   tests/ha/run.sh up     start both, set Home Assistant up and add the dongle to it
#   tests/ha/run.sh test   the same, then run the checks (tests/ha/ha_test.py)
#   tests/ha/run.sh stop   stop both; "up" continues with the same Home Assistant
#   tests/ha/run.sh down   remove both, with Home Assistant's data and the build cache
#
# Home Assistant: http://127.0.0.1:18123 (user "test", password "riden-test"), the dongle's page:
# http://127.0.0.1:18080. HA_PORT, DONGLE_PORT and BIND change that; the password is public, so
# keep BIND off your LAN.
set -eu
cd "$(dirname "$0")"
start() {
  # A new dongle container each time, so it runs the code as it is now (Home Assistant stays).
  docker compose up -d --no-deps --force-recreate dongle
  docker compose up -d homeassistant
}
case "${1:-}" in
  up) start; docker compose exec -T dongle python3 /repo/tests/ha/ha_test.py --setup-only ;;
  test) start; docker compose exec -T dongle python3 /repo/tests/ha/ha_test.py ;;
  stop) docker compose stop ;;
  down) docker compose down --volumes ;;
  *) sed -n '2,11p' "$0"; exit 2 ;;
esac

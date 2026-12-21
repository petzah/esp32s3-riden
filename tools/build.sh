#!/usr/bin/env bash
# Builds the firmware with docker-compose.yml (ESPHome's image, cached toolchains and build
# folders), optionally signs it for a release.
#
#   tools/build.sh [-j N] [board ...]                 compile (default: every board); images in dist/dev/<board>/
#   tools/build.sh --release X.Y.Z [-j N] [board ...] compile, sign and check; files in dist/vX.Y.Z
#   tools/build.sh --clean-cache                     drop the cache volume (next build is cold)
#
# Boards: s3 (riden.yaml: ESP32-S3 Super Mini and ESP32-S3-MINI board), xiao-s3, xiao-c6,
# xiao-c5, supermini-c3, supermini-c6.
# -j N builds N boards at once (default 3). The first board of each chip family builds alone,
# so a cold cache downloads ESP-IDF and each compiler only once.
# --release needs a clean checkout whose riden.yaml has that version, and the signing key in
# RIDEN_SIGNING_KEY (default ~/.config/riden-signing/primary.pem). RIDEN_SECRETS (default
# secrets.yaml) names a secrets.yaml whose values must not appear in any image.
set -eu
cd "$(dirname "$0")/.."
ALL_BOARDS="s3 xiao-s3 xiao-c6 xiao-c5 supermini-c3 supermini-c6"
JOBS=3
RELEASE=""
BOARDS=""
while [ $# -gt 0 ]; do
  case "$1" in
    -j) JOBS=$2; shift 2 ;;
    --release) RELEASE=$2; shift 2 ;;
    --clean-cache) docker compose down --volumes 2>/dev/null; docker volume rm -f riden-build_esphome-cache riden-build_idf-cache >/dev/null; echo "caches removed"; exit 0 ;;
    -h|--help) sed -n '2,15p' "$0"; exit 0 ;;
    *) BOARDS="$BOARDS $1"; shift ;;
  esac
done
[ -n "$BOARDS" ] || BOARDS=$ALL_BOARDS
for b in $BOARDS; do
  case " $ALL_BOARDS " in *" $b "*) ;; *) echo "unknown board: $b (boards: $ALL_BOARDS)" >&2; exit 2 ;; esac
done

yaml_of() { [ "$1" = s3 ] && echo riden.yaml || echo "riden-$1.yaml"; }
build_dir_of() { [ "$1" = s3 ] && echo .esphome/build/riden/build || echo ".esphome/build/riden-$1/build"; }

if [ -n "$RELEASE" ]; then
  export RIDEN_SIGNING_KEY="${RIDEN_SIGNING_KEY:-$HOME/.config/riden-signing/primary.pem}"
  [ -r "$RIDEN_SIGNING_KEY" ] || { echo "signing key not readable: $RIDEN_SIGNING_KEY" >&2; exit 2; }
  [ -z "$(git status --porcelain)" ] || { echo "--release needs a clean checkout" >&2; exit 2; }
  grep -q "version: \"$RELEASE\"" riden.yaml || { echo "riden.yaml doesn't have version $RELEASE" >&2; exit 2; }
fi

LOGS=$(mktemp -d)
compile() {  # board: writes $LOGS/<board>.log, and $LOGS/<board>.ok on success
  local start flash
  start=$(date +%s)
  if docker compose run --rm -T esphome compile "$(yaml_of "$1")" >"$LOGS/$1.log" 2>&1; then
    touch "$LOGS/$1.ok"
    flash=$(tr '\r' '\n' <"$LOGS/$1.log" | grep -o 'Flash: \[[^]]*\] *[0-9.]*%' | tail -1 | sed 's/.*\] *//')
    echo "  $1: ok in $(( $(date +%s) - start )) s (flash $flash)"
  else
    echo "  $1: FAILED after $(( $(date +%s) - start )) s, see $LOGS/$1.log"
  fi
}

total_start=$(date +%s)
arch_of() { case "$1" in s3|xiao-s3) echo xtensa ;; *) echo riscv ;; esac; }
echo "Building:$BOARDS (up to $JOBS at once)"
# The first board of each chip family builds alone, so a cold cache downloads ESP-IDF and
# each compiler only once.
rest=""
seen=""
for b in $BOARDS; do
  a=$(arch_of "$b")
  case " $seen " in
    *" $a "*) rest="$rest $b" ;;
    *) seen="$seen $a"; compile "$b" ;;
  esac
done
for b in $rest; do
  while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do sleep 1; done
  compile "$b" &
done
wait
echo "Built in $(( $(date +%s) - total_start )) s"
for b in $BOARDS; do
  [ -f "$LOGS/$b.ok" ] || { echo "build failed: $b" >&2; exit 1; }
done
# The images (unsigned) where they can be reached: the build folders are in a Docker volume.
copy=""
for b in $BOARDS; do
  copy="$copy mkdir -p dist/dev/$b && cp $(build_dir_of "$b")/firmware.factory.bin $(build_dir_of "$b")/firmware.ota.bin dist/dev/$b/ &&"
done
docker compose run --rm -T --entrypoint sh esphome -c "$copy chown -R $(id -u):$(id -g) dist" >/dev/null
echo "Images (unsigned): dist/dev/<board>/firmware.factory.bin (USB, offset 0) and firmware.ota.bin"

if [ -n "$RELEASE" ]; then
  echo "Signing into dist/v$RELEASE"
  for b in $BOARDS; do
    board_arg=""
    [ "$b" = s3 ] || board_arg="--board $b"
    docker compose run --rm -T --entrypoint python3 esphome tools/make_release.py --build "$(build_dir_of "$b")" \
      $board_arg --version "$RELEASE" --key /key/primary.pem --out "dist/v$RELEASE" | grep -E "signature|written"
  done
  docker compose run --rm -T --entrypoint chown esphome -R "$(id -u):$(id -g)" "dist/v$RELEASE"
  SECRETS="${RIDEN_SECRETS:-secrets.yaml}"
  if [ -f "$SECRETS" ]; then  # none of the local secrets may be in an image
    python3 - "dist/v$RELEASE" "$SECRETS" <<'EOF'
import glob, sys
values = [l.split(':', 1)[1].strip().strip('"\'') for l in open(sys.argv[2])
          if ':' in l and not l.lstrip().startswith('#')]
bad = [f for f in glob.glob(sys.argv[1] + '/*.bin') if any(v and v.encode() in open(f, 'rb').read() for v in values)]
print('secret scan:', 'LEAK in ' + ', '.join(bad) if bad else 'clean')
sys.exit(1 if bad else 0)
EOF
  else
    echo "secret scan skipped: no $SECRETS (set RIDEN_SECRETS to your secrets.yaml)"
  fi
fi

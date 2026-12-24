#!/usr/bin/env python3
"""Prepare the release assets for one firmware version and one board.

From an `esphome compile riden-supermini-s3.yaml` build this writes, into --out:
  riden-dongle-vX.Y.Z-supermini-s3.ota.bin      the app image, signed (RSA-3072, Secure Boot v2 block)
  riden-dongle-vX.Y.Z-supermini-s3-factory.bin  the full image for USB flashing (bootloader, partitions, app)
  manifest.json                                 ESP Web Tools manifest; the dongle's update check reads it

For another board, give --board (its name after "riden-"):
  esphome compile riden-xiao-c6.yaml
  make_release.py --board xiao-c6 ...  ->  riden-dongle-vX.Y.Z-xiao-c6.ota.bin,
      riden-dongle-vX.Y.Z-xiao-c6-factory.bin, manifest-xiao-c6.json
supermini-s3's manifest has no board name: dongles in use look for manifest.json.
Each board has its own manifest (the board file's update_manifest), so a dongle is only
ever offered its own board's image. The manifest's chip family is read from the image.

The dongle accepts an update only if it is signed with one of the keys whose digests
are listed under `signed_ota_verification` in riden.yaml.

Run with the Python that has ESPHome (and so espsecure) installed:
  python tools/make_release.py --build <dir>/.esphome/build/riden-supermini-s3/build --version 2.1.0 \
      --key ~/.config/riden-signing/primary.pem --out <dir>
  python tools/make_release.py --build <dir>/.esphome/build/riden-xiao-c6/build --board xiao-c6 \
      --version 2.1.0 --key ~/.config/riden-signing/primary.pem --out <dir>
"""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

REPO = "https://github.com/petzah/esp32s3-riden"
# esp_image_header_t.chip_id (ESP-IDF esp_app_format.h) -> ESP Web Tools chipFamily
CHIP_FAMILIES = {0x0000: "ESP32", 0x0002: "ESP32-S2", 0x0005: "ESP32-C3", 0x0009: "ESP32-S3",
                 0x000C: "ESP32-C2", 0x000D: "ESP32-C6", 0x0010: "ESP32-H2", 0x0017: "ESP32-C5"}
DEFAULT_BOARD = "supermini-s3"  # its manifest is manifest.json
BOARD_NAMES = {DEFAULT_BOARD: "ESP32-S3 Super Mini", "mini-s3": "ESP32-S3-MINI board",
               "xiao-s3": "XIAO ESP32S3", "xiao-c6": "XIAO ESP32C6", "xiao-c5": "XIAO ESP32-C5",
               "supermini-c3": "ESP32-C3 Super Mini", "supermini-c6": "ESP32-C6 Super Mini"}


def chip_family(image: Path) -> str:
    """The chip an ESP-IDF app image was built for, from its header."""
    head = image.read_bytes()[:24]
    if len(head) < 24 or head[0] != 0xE9:
        sys.exit(f"{image}: not an ESP app image")
    chip_id = int.from_bytes(head[12:14], "little")
    if chip_id not in CHIP_FAMILIES:
        sys.exit(f"{image}: unknown chip id 0x{chip_id:04x}")
    return CHIP_FAMILIES[chip_id]


def espsecure(*args: str) -> None:
    subprocess.run([sys.executable, "-m", "espsecure", *args], check=True, stdout=subprocess.DEVNULL)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", required=True, type=Path, help="ESPHome build dir with firmware.ota.bin")
    ap.add_argument("--version", required=True, help="release version, e.g. 1.11.0 (no leading v)")
    ap.add_argument("--key", required=True, type=Path, help="private signing key (PEM)")
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--repo", default=REPO, help="GitHub repository URL the assets are published in")
    ap.add_argument("--board", default=DEFAULT_BOARD, choices=sorted(BOARD_NAMES),
                    help="board file name after 'riden-'; default: %(default)s")
    ap.add_argument("--name", default="Riden PSU dongle")
    args = ap.parse_args()

    version = args.version.lstrip("v")
    tag = f"v{version}"
    suffix = f"-{args.board}"
    name = f"{args.name} ({BOARD_NAMES[args.board]})"
    args.out.mkdir(parents=True, exist_ok=True)
    app = args.build / "firmware.ota.bin"
    factory = args.build / "firmware.factory.bin"
    for f in (app, factory):
        if not f.is_file():
            sys.exit(f"missing {f}")

    family = chip_family(app)
    ota_name = f"riden-dongle-{tag}{suffix}.ota.bin"
    factory_name = f"riden-dongle-{tag}{suffix}-factory.bin"
    manifest_name = "manifest.json" if args.board == DEFAULT_BOARD else f"manifest{suffix}.json"
    signed = args.out / ota_name
    espsecure("sign-data", "--version", "2", "--keyfile", str(args.key), "--output", str(signed), str(app))
    # Check the signature with the public half before anything is published.
    espsecure("verify-signature", "--version", "2", "--keyfile", str(args.key), str(signed))
    shutil.copyfile(factory, args.out / factory_name)

    md5 = hashlib.md5(signed.read_bytes()).hexdigest()
    download = f"{args.repo}/releases/download/{tag}"
    manifest = {
        "name": name,
        "version": version,
        "home_assistant_domain": "esphome",
        "new_install_prompt_erase": True,
        "builds": [
            {
                "chipFamily": family,
                "parts": [{"path": f"{download}/{factory_name}", "offset": 0}],
                "ota": {
                    "path": f"{download}/{ota_name}",
                    "md5": md5,
                    "release_url": f"{args.repo}/releases/tag/{tag}",
                    "summary": f"Release {tag} for the {BOARD_NAMES[args.board]}",
                },
            }
        ],
    }
    (args.out / manifest_name).write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"{signed.name}: {signed.stat().st_size} bytes, md5 {md5}, signature OK")
    print(f"{factory_name}: {(args.out / factory_name).stat().st_size} bytes")
    print(f"{manifest_name} written ({family})")
    return 0


if __name__ == "__main__":
    sys.exit(main())

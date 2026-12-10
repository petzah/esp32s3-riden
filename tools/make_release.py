#!/usr/bin/env python3
"""Prepare the release assets for one firmware version.

From an `esphome compile riden.yaml` build this writes, into --out:
  riden-dongle-vX.Y.Z.ota.bin       the app image, signed (RSA-3072, Secure Boot v2 block)
  riden-dongle-vX.Y.Z-factory.bin   the full image for USB flashing (bootloader, partitions, app)
  manifest.json                     ESP Web Tools manifest; the dongle's update check reads it

The dongle accepts an update only if it is signed with one of the keys whose digests
are listed under `signed_ota_verification` in riden.yaml.

Run with the Python that has ESPHome (and so espsecure) installed:
  python tools/make_release.py --build <dir>/.esphome/build/riden/build --version 2.1.0 \
      --key ~/.config/riden-signing/primary.pem --out <dir>
"""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

REPO = "https://github.com/petzah/esp32s3-riden"
CHIP_FAMILY = "ESP32-S3"


def espsecure(*args: str) -> None:
    subprocess.run([sys.executable, "-m", "espsecure", *args], check=True, stdout=subprocess.DEVNULL)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", required=True, type=Path, help="ESPHome build dir with firmware.ota.bin")
    ap.add_argument("--version", required=True, help="release version, e.g. 1.11.0 (no leading v)")
    ap.add_argument("--key", required=True, type=Path, help="private signing key (PEM)")
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--repo", default=REPO, help="GitHub repository URL the assets are published in")
    ap.add_argument("--name", default="Riden PSU dongle")
    args = ap.parse_args()

    version = args.version.lstrip("v")
    tag = f"v{version}"
    args.out.mkdir(parents=True, exist_ok=True)
    app = args.build / "firmware.ota.bin"
    factory = args.build / "firmware.factory.bin"
    for f in (app, factory):
        if not f.is_file():
            sys.exit(f"missing {f}")

    ota_name = f"riden-dongle-{tag}.ota.bin"
    factory_name = f"riden-dongle-{tag}-factory.bin"
    signed = args.out / ota_name
    espsecure("sign-data", "--version", "2", "--keyfile", str(args.key), "--output", str(signed), str(app))
    # Check the signature with the public half before anything is published.
    espsecure("verify-signature", "--version", "2", "--keyfile", str(args.key), str(signed))
    shutil.copyfile(factory, args.out / factory_name)

    md5 = hashlib.md5(signed.read_bytes()).hexdigest()
    download = f"{args.repo}/releases/download/{tag}"
    manifest = {
        "name": args.name,
        "version": version,
        "home_assistant_domain": "esphome",
        "new_install_prompt_erase": True,
        "builds": [
            {
                "chipFamily": CHIP_FAMILY,
                "parts": [{"path": f"{download}/{factory_name}", "offset": 0}],
                "ota": {
                    "path": f"{download}/{ota_name}",
                    "md5": md5,
                    "release_url": f"{args.repo}/releases/tag/{tag}",
                    "summary": f"Release {tag}",
                },
            }
        ],
    }
    (args.out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"{signed.name}: {signed.stat().st_size} bytes, md5 {md5}, signature OK")
    print(f"{factory_name}: {(args.out / factory_name).stat().st_size} bytes")
    print("manifest.json written")
    return 0


if __name__ == "__main__":
    sys.exit(main())

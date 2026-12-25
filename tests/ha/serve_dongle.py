#!/usr/bin/env python3
"""Runs the simulated dongle for the Home Assistant test: builds tests/host-test.yaml, starts the
RD6030 simulator and the program, and restarts the program when it exits (the test kills it to
restart the dongle). Runs in ESPHome's image, see docker-compose.yml."""

import asyncio
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import run_host_test as host  # noqa: E402

WORK = Path("/work")


async def forward():
    """Port 18081 -> the dongle's web page: test builds serve it on the loopback address only."""
    async def pipe(reader, writer):
        try:
            while data := await reader.read(65536):
                writer.write(data)
                await writer.drain()
        except OSError:
            pass
        finally:
            writer.close()

    async def client(reader, writer):
        try:
            up_reader, up_writer = await asyncio.open_connection("127.0.0.1", 18080)
        except OSError:
            writer.close()  # the dongle is restarting
            return
        await asyncio.gather(pipe(reader, up_writer), pipe(up_reader, writer))

    async with await asyncio.start_server(client, "0.0.0.0", 18081) as server:
        await server.serve_forever()


def pairing_key(data):
    """The record with Home Assistant's key (ESPHome's NOISE_PSK_PREF_HASH). The other settings start
    from the defaults, but Home Assistant is kept between runs and only connects with this key."""
    while len(data) >= 5:
        pref, size = struct.unpack_from("<IB", data)
        if pref == 88491486:
            return data[:5 + size]
        data = data[5 + size:]
    return b""


def main():
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    for name in ("sim.pid", "device.pid", "latest-release", "latest-release.installed"):
        (WORK / name).unlink(missing_ok=True)
    prefs = WORK / "prefs" / "riden-host-test.prefs"
    key = pairing_key(prefs.read_bytes()) if prefs.exists() else b""
    shutil.rmtree(WORK / "prefs", ignore_errors=True)
    prefs.parent.mkdir()
    prefs.write_bytes(key)
    tty = WORK / "ttyRIDEN"
    program = host.build(WORK, tty)
    sim = subprocess.Popen([sys.executable, str(host.HERE / "rd6030_sim.py"), str(tty)],
                           stdout=open(WORK / "sim.log", "w"), stderr=subprocess.STDOUT)
    (WORK / "sim.pid").write_text(str(sim.pid))
    time.sleep(1)
    env = dict(os.environ, ESPHOME_PREFDIR=str(WORK / "prefs"), RIDEN_TEST_IN_USE="1")
    log = open(WORK / "device.log", "w")
    threading.Thread(target=lambda: asyncio.run(forward()), daemon=True).start()
    device = None
    try:
        while sim.poll() is None:
            device = subprocess.Popen([str(program)], stdout=log, stderr=subprocess.STDOUT, env=env)
            (WORK / "device.pid").write_text(str(device.pid))
            print("dongle started", flush=True)
            device.wait()
            time.sleep(1)
    finally:
        for p in (device, sim):
            if p is not None and p.poll() is None:
                p.terminate()


if __name__ == "__main__":
    main()

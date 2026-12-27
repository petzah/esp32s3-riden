#!/usr/bin/env python3
"""Minimal Riden RD6030 Modbus RTU simulator on a pseudo-terminal.

Usage: rd6030_sim.py <symlink-path> [--model-id 60301] [--delay-ms 30] [--start-unplugged]

Creates a pty, symlinks its slave end to <symlink-path> (use it as the
`port:` of a host-platform ESPHome uart) and answers like the PSU, with a
10 ohm resistive load on the output. Sending SIGUSR1 toggles "unplugged"
mode (no responses) to exercise disconnect handling. Writes are logged.
"""

import argparse
import os
import pty
import select
import signal
import sys
import time
import tty

LOAD_OHMS = 10.0


def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def with_crc(frame: bytes) -> bytes:
    c = crc16(frame)
    return frame + bytes([c & 0xFF, c >> 8])


class Psu:
    def __init__(self, model_id: int):
        self.r = [0] * 256
        r = self.r
        r[0] = model_id
        r[1], r[2] = 0, 12345  # serial
        r[3] = 147  # firmware 1.47
        r[4], r[5] = 0, 31  # +31 C
        r[8], r[9] = 1200, 500  # 12.00 V, 5.00 A
        r[14] = 6250  # 62.50 V input
        r[34], r[35] = 1, 4  # probe -4 C
        r[38], r[39] = 0, 1500  # 1.500 Ah
        r[40], r[41] = 0, 18000  # 18.000 Wh
        r[66:73] = [0, 0, 0, 1, 0, 0, 3]
        r[80:84] = [1200, 500, 6200, 3100]
        r[84:88] = [500, 100, 600, 200]  # M1: 5.00 V, 1.00 A, OVP 6.00 V, OCP 2.00 A
        for n in range(2, 10):  # M2..M9 as from the factory
            r[80 + 4 * n:84 + 4 * n] = [500, 3010, 6200, 3020]
        r[19] = 0  # M0 after power-on
        # Protection limits in force. Like fw 1.47: recalling Mn (n >= 1) activates Mn's OVP/OCP
        # without copying them into 82/83; writing 82/83 takes effect at once; writing the
        # recalled preset's own copy has no effect until the next recall.
        self.active_ovp, self.active_ocp = r[82], r[83]
        self.mah, self.mwh = 1500.0, 18000.0  # counters behind regs 38-41 (milli-units)
        self.last = time.monotonic()
        self.last_request = 0.0  # keypad-lock model: locked while polled, released after 3 s quiet

    def wrote(self, start, count):
        # Writing M0's OVP/OCP (82/83) changes the active limits at once.
        if start <= 82 < start + count:
            self.active_ovp = self.r[82]
        if start <= 83 < start + count:
            self.active_ocp = self.r[83]

    def refresh(self):
        r = self.r
        now = time.monotonic()
        dt, self.last = now - self.last, now
        on = r[18] != 0
        v_set, i_set = r[8] / 100, r[9] / 100
        if not on:
            v = i = 0.0
            r[17] = 0
        else:
            i = v_set / LOAD_OHMS
            if i > i_set:
                i, v, r[17] = i_set, i_set * LOAD_OHMS, 1  # CC
            else:
                v, r[17] = v_set, 0  # CV
        r[10], r[11] = round(v * 100), round(i * 100)
        p = round(v * i * 100)
        r[12], r[13] = p >> 16, p & 0xFFFF
        # Ah / Wh counters accumulate while the output delivers current
        self.mah += i * dt / 3.6
        self.mwh += v * i * dt / 3.6
        mah, mwh = int(self.mah), int(self.mwh)
        r[38], r[39], r[40], r[41] = mah >> 16, mah & 0xFFFF, mwh >> 16, mwh & 0xFFFF
        # OVP trips if the OVP limit is below the set voltage while on. Like the real PSU
        # the flag stays latched (output off) until the limit is raised again.
        if on and self.active_ovp < r[8]:
            r[16], r[18] = 1, 0
        elif r[16] == 1 and self.active_ovp >= r[8]:
            r[16] = 0

    def panel(self, preset=None, volts=None):
        # The front panel, measured on fw 1.47: a recall loads the preset (output off) but leaves
        # register 19 as it was; a value set by hand copies the live V and I into M0.
        r = self.r
        if preset is not None:
            base = 80 + 4 * preset
            r[8], r[9], r[18] = r[base], r[base + 1], 0
            self.active_ovp, self.active_ocp = r[base + 2], r[base + 3]
        else:
            r[8] = volts
            r[80], r[81] = r[8], r[9]
        print(f"[sim] panel: preset={preset} volts={volts} (register 19: {r[19]})", flush=True)

    def handle(self, req: bytes):
        if len(req) < 8 or crc16(req) != 0 or req[0] != 1:
            return None
        # Like the stock Riden firmware: remote requests lock the keypad; the lock is
        # released a few seconds after the last request. The first reply after a quiet
        # period still shows the released state.
        now = time.monotonic()
        self.r[15] = 1 if now - self.last_request < 3.0 else 0
        self.last_request = now
        fc = req[1]
        start = (req[2] << 8) | req[3]
        if fc == 0x03:
            count = (req[4] << 8) | req[5]
            if count > 20 or start + count > 256:
                return with_crc(bytes([1, 0x83, 2]))
            self.refresh()
            body = b"".join(self.r[a].to_bytes(2, "big") for a in range(start, start + count))
            return with_crc(bytes([1, 3, 2 * count]) + body)
        if fc == 0x06:
            value = (req[4] << 8) | req[5]
            print(f"[sim] write reg {start} = {value}", flush=True)
            self.r[start] = value
            self.wrote(start, 1)
            # Like fw 1.47: 19 = 0 (M0) only changes the number, and 8/9 never change 80/81.
            if start == 19 and 1 <= value <= 9:  # recall preset Mn
                base = 80 + 4 * value
                self.r[8], self.r[9] = self.r[base] or 500, self.r[base + 1] or 100
                self.active_ovp, self.active_ocp = self.r[base + 2], self.r[base + 3]
            return req[:6] + with_crc(req[:6])[6:]
        if fc == 0x10:
            count = (req[4] << 8) | req[5]
            values = [int.from_bytes(req[7 + 2 * i:9 + 2 * i], "big") for i in range(count)]
            print(f"[sim] write regs {start}..{start + count - 1} = {values}", flush=True)
            self.r[start:start + count] = values
            self.wrote(start, count)
            return with_crc(req[:6])
        return with_crc(bytes([1, fc | 0x80, 1]))


def expected_len(buf: bytes):
    if len(buf) < 2:
        return None
    if buf[1] == 0x10:
        return 9 + buf[6] if len(buf) >= 7 else None
    return 8


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("link")
    ap.add_argument("--model-id", type=int, default=60301)
    ap.add_argument("--alt-model-id", type=int, default=60062, help="model after SIGUSR2 (default RD6006)")
    ap.add_argument("--delay-ms", type=int, default=30)
    ap.add_argument("--start-unplugged", action="store_true")
    args = ap.parse_args()

    master, slave = pty.openpty()
    tty.setraw(slave)
    tty.setraw(master)
    if os.path.lexists(args.link):
        os.unlink(args.link)
    os.symlink(os.ttyname(slave), args.link)

    psu = Psu(args.model_id)
    state = {"unplugged": args.start_unplugged}

    def toggle(*_):
        state["unplugged"] = not state["unplugged"]
        print(f"[sim] unplugged={state['unplugged']}", flush=True)

    signal.signal(signal.SIGUSR1, toggle)

    def swap_model(*_):
        # Another PSU behind the dongle: only the model id changes; the dongle notices after a
        # reconnect (unplug/plug in).
        psu.r[0] = args.alt_model_id if psu.r[0] == args.model_id else args.model_id
        print(f"[sim] model id {psu.r[0]}", flush=True)

    signal.signal(signal.SIGUSR2, swap_model)

    def power_cycle(*_):
        # The PSU turned off and on: M0 is active, with its stored values.
        r = psu.r
        r[19], r[18], r[16] = 0, r[68], 0
        r[8], r[9] = r[80], r[81]
        psu.active_ovp, psu.active_ocp = r[82], r[83]
        print("[sim] power cycle", flush=True)

    signal.signal(signal.SIGHUP, power_cycle)
    # Front panel: SIGRTMIN+n recalls preset Mn (1..9), SIGRTMIN+10 sets 5.10 V by hand.
    for n in range(1, 10):
        signal.signal(signal.SIGRTMIN + n, lambda *_, n=n: psu.panel(preset=n))
    signal.signal(signal.SIGRTMIN + 10, lambda *_: psu.panel(volts=510))
    print(f"[sim] RD6030 simulator on {os.ttyname(slave)} -> {args.link}", flush=True)

    buf = b""
    while True:
        ready, _, _ = select.select([master], [], [], 0.05)
        if not ready:
            buf = b""  # inter-frame silence resets framing
            continue
        buf += os.read(master, 256)
        n = expected_len(buf)
        if n is None or len(buf) < n:
            continue
        req, buf = buf[:n], buf[n:]
        if state["unplugged"]:
            continue
        rsp = psu.handle(req)
        if rsp:
            time.sleep(args.delay_ms / 1000)
            os.write(master, rsp)


if __name__ == "__main__":
    sys.exit(main())

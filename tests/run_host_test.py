#!/usr/bin/env python3
"""End-to-end test: build the riden component for the ESPHome `host` platform,
run it against the RD6030 simulator on a pty and drive it over the native API.

Run with the Python that has ESPHome installed:
    python tests/run_host_test.py --workdir /some/scratch/dir
"""

import argparse
import asyncio
import base64
import gzip
import json
import math
import re
import os
from pathlib import Path
import shutil
import signal
import socket
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.parse

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
API_PORT = 16053
OTA_PORT = 18266
WEB = "http://127.0.0.1:18080"


LOGIN = {"value": None}  # Authorization header sent with every request, once the login is on


def login(password, user="admin"):
    return "Basic " + base64.b64encode(f"{user}:{password}".encode()).decode()


def http(method, path, timeout=5, body=None, headers=None):
    """Returns (status, headers, body bytes) without raising on HTTP errors.

    `body` (a dict or list) is sent as JSON, bytes as they are.
    """
    import urllib.request

    data = None
    headers = dict(headers or {})
    if LOGIN["value"]:
        headers.setdefault("Authorization", LOGIN["value"])
    if isinstance(body, bytes):
        data = body
        headers.setdefault("Content-Type", "application/octet-stream")
    elif body is not None:
        data = json.dumps(body).encode()
        headers.setdefault("Content-Type", "application/json")
    req = urllib.request.Request(WEB + path, method=method, data=data, headers=headers)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, r.headers, r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.headers, e.read()


def state():
    status, _, body = http("GET", "/api/state")
    assert status == 200, status
    return json.loads(body)


def api(method, route, body=None, headers=None):
    """REST API v1: returns (status, parsed JSON or None)."""
    status, _, raw = http(method, "/api/v1/" + route, body=body, headers=headers)
    return status, json.loads(raw) if raw else None


MCP_META = {
    "io.modelcontextprotocol/protocolVersion": "2026-07-28",
    "io.modelcontextprotocol/clientCapabilities": {},
    "io.modelcontextprotocol/clientInfo": {"name": "run_host_test", "version": "1"},
}


def mcp(method, params=None, modern=False, rpc_id=1, path="/mcp", headers=None):
    """One MCP request; returns (HTTP status, headers, parsed JSON or None).

    modern: the 2026-07-28 form (_meta and the mirrored headers), else a 2025 session request.
    """
    params = dict(params or {})
    hdrs = {"Accept": "application/json, text/event-stream"}
    if modern:
        params["_meta"] = MCP_META
        hdrs.update({"MCP-Protocol-Version": "2026-07-28", "Mcp-Method": method})
        if method == "tools/call":
            hdrs["Mcp-Name"] = params["name"]
    else:
        hdrs["MCP-Protocol-Version"] = "2025-06-18"
    hdrs.update(headers or {})
    msg = {"jsonrpc": "2.0", "method": method, "params": params}
    if rpc_id is not None:
        msg["id"] = rpc_id
    status, h, raw = http("POST", path, body=msg, headers=hdrs)
    return status, h, json.loads(raw) if raw else None


def tool(name, arguments=None, modern=False):
    """Calls an MCP tool: returns (isError, text, structuredContent)."""
    _, _, r = mcp("tools/call", {"name": name, "arguments": arguments or {}}, modern=modern)
    res = r["result"]
    return res["isError"], res["content"][0]["text"], res.get("structuredContent")


def build(workdir: Path, tty: Path) -> Path:
    """Compile tests/host-test.yaml, pointing the UART at the simulator pty.

    The uart `port:` validator only accepts two-level paths such as /dev/x, so the
    YAML holds a placeholder that is swapped in the generated main.cpp.
    """
    if (workdir / "components").exists():
        shutil.rmtree(workdir / "components")
    shutil.copytree(ROOT / "components", workdir / "components")
    (workdir / "tests").mkdir(parents=True, exist_ok=True)
    shutil.copy(HERE / "host-test.yaml", workdir / "tests" / "host-test.yaml")
    if (workdir / "tests" / "test_components").exists():
        shutil.rmtree(workdir / "tests" / "test_components")
    shutil.copytree(HERE / "test_components", workdir / "tests" / "test_components")

    import esphome.__main__ as esphome_main
    from esphome.core import CORE

    original_write_cpp = esphome_main.write_cpp

    def write_cpp(config):
        rc = original_write_cpp(config)
        main_cpp = Path(CORE.relative_src_path("main.cpp"))
        text = main_cpp.read_text().replace('"/dev/ttyRIDEN"', f'"{tty}"')
        text = text.replace('"/tmp/riden-test-latest"', f'"{workdir / "latest-release"}"')
        main_cpp.write_text(text)
        return rc

    esphome_main.write_cpp = write_cpp
    rc = esphome_main.run_esphome(["esphome", "compile", str(workdir / "tests" / "host-test.yaml")])
    if rc:
        sys.exit(f"build failed ({rc})")
    return Path(CORE.firmware_bin)


class Checker:
    def __init__(self):
        self.failures = 0

    def check(self, ok: bool, what: str):
        print(f"  [{'PASS' if ok else 'FAIL'}] {what}", flush=True)
        if not ok:
            self.failures += 1


def log_lines(after):
    """(sequence number of the last line, the log lines after `after`)."""
    lines, more = [], True
    while more:
        page = json.loads(http("GET", f"/api/logs?after={after}")[2])
        lines += [t for _, _, t in page["lines"]]
        after, more = page["next"], page["more"]
    return after, lines


async def run_tests(sim: subprocess.Popen, sim_log: Path, restart_device, program: Path) -> int:
    from aioesphomeapi import APIClient

    client = APIClient("127.0.0.1", API_PORT, None)
    for _ in range(50):
        try:
            await client.connect(login=True)
            break
        except Exception:  # noqa: BLE001 - device still starting
            await asyncio.sleep(0.2)
    else:
        sys.exit("could not connect to the host device API")

    entities, _ = await client.list_entities_services()
    by_name = {e.name: e for e in entities}
    states = {}
    counts = {}  # state messages received per entity key
    changed = asyncio.Event()

    def on_state(state):
        states[state.key] = state
        counts[state.key] = counts.get(state.key, 0) + 1
        changed.set()

    client.subscribe_states(on_state)

    def value(name):
        s = states.get(by_name[name].key)
        if s is None:
            return None
        if getattr(s, "missing_state", False):
            return math.nan
        return s.state

    async def wait_for(name, predicate, timeout=8.0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            v = value(name)
            try:
                if v is not None and predicate(v):
                    return v
            except TypeError:
                pass
            changed.clear()
            try:
                await asyncio.wait_for(changed.wait(), 0.25)
            except asyncio.TimeoutError:
                pass
        return value(name)

    def approx(target, tol=0.006):
        return lambda v: isinstance(v, (int, float)) and not math.isnan(v) and abs(v - target) <= tol

    def eq(target):
        return lambda v: v == target

    c = Checker()

    async def expect(name, predicate, desc, timeout=8.0):
        v = await wait_for(name, predicate, timeout)
        ok = False
        try:
            ok = v is not None and predicate(v)
        except TypeError:
            pass
        c.check(ok, f"{desc} (got {v!r})")

    print("Keypad released at boot (remote_control_on_boot: false):")
    await expect("Remote Control", eq(False), "HA Remote Control switch off after boot")
    await expect("Status", eq("Front panel"), "status 'Front panel'")
    sim.send_signal(signal.SIGUSR1)  # plug the PSU in: it must still not be polled
    await asyncio.sleep(2.5)
    st = state()
    c.check(st["paused"], "state reports paused after boot")
    c.check(st["link"]["ok"] + st["link"]["failed"] == 0,
            f"no requests sent to the PSU after boot ({st['link']['ok']} ok, {st['link']['failed']} failed)")
    sim.send_signal(signal.SIGUSR1)  # unplug again for the tests below
    await asyncio.sleep(0.2)
    client.switch_command(by_name["Remote Control"].key, True)
    await expect("Remote Control", eq(True), "HA switch turns remote control on")

    print("PSU silent at boot:")
    await expect("PSU Connected", eq(False), "PSU not connected")
    await expect("Status", eq("Disconnected"), "status Disconnected")
    sim.send_signal(signal.SIGUSR1)  # "plug in" the PSU

    print("Detection and initial state:")
    await expect("PSU Connected", eq(True), "PSU connected")
    await expect("Model", eq("RD6030"), "model detected")
    await expect("Firmware Version", eq("1.47"), "firmware version")
    await expect("Serial Number", eq("00012345"), "serial number")
    await expect("Voltage Setpoint", approx(12.0), "voltage setpoint 12.00 V")
    await expect("Current Setpoint", approx(5.0), "current setpoint 5.00 A")
    await expect("OVP Limit", approx(62.0), "OVP limit 62.00 V")
    await expect("OCP Limit", approx(31.0), "OCP limit 31.00 A")
    await expect("Backlight", approx(3), "backlight 3")
    await expect("Buzzer", eq(True), "buzzer on")
    await expect("Output", eq(False), "output off")
    await expect("OVP Limit", approx(62.0), "M0 active after power-on: OVP from register 82")
    await expect("Status", eq("Off"), "status Off")
    await expect("Internal Temperature", approx(31), "internal temperature 31 C")
    await expect("Probe Temperature", approx(-4), "probe temperature -4 C (sign register)")
    await expect("Input Voltage", approx(62.5), "input voltage 62.50 V")
    await expect("Charge", approx(1.5, 0.0006), "charge 1.500 Ah")
    await expect("Energy", approx(18.0, 0.0006), "energy 18.000 Wh")
    await asyncio.sleep(0.5)
    c.check("write regs 48..53" in sim_log.read_text(), "PSU clock synced on connect")

    print("Output on, constant voltage (12 V into 10 ohm):")
    client.switch_command(by_name["Output"].key, True)
    await expect("Output", eq(True), "output switch on")
    await expect("Status", eq("CV"), "status CV")
    await expect("Output Voltage", approx(12.0), "output voltage 12.00 V")
    await expect("Output Current", approx(1.2), "output current 1.20 A")
    await expect("Output Power", approx(14.4), "output power 14.40 W")
    await expect("Constant Current", eq(False), "not in CC")

    print("Current limit 0.5 A -> constant current:")
    client.number_command(by_name["Current Setpoint"].key, 0.5)
    await expect("Current Setpoint", approx(0.5), "current setpoint 0.50 A")
    await expect("Status", eq("CC"), "status CC")
    await expect("Constant Current", eq(True), "CC binary sensor on")
    await expect("Output Voltage", approx(5.0), "output voltage drops to 5.00 V")

    print("Voltage setpoint rounding:")
    client.number_command(by_name["Voltage Setpoint"].key, 23.45)
    await expect("Voltage Setpoint", approx(23.45), "voltage setpoint 23.45 V")
    c.check("write reg 8 = 2345" in sim_log.read_text(), "raw register value 2345 written")

    print("Rapid slider changes are coalesced:")
    for v in (10.0, 10.5, 11.0, 11.5, 12.0):
        client.number_command(by_name["Voltage Setpoint"].key, v)
    await expect("Voltage Setpoint", approx(12.0), "final voltage setpoint 12.00 V")
    writes = sim_log.read_text().count("write reg 8 =")
    c.check(writes < 1 + 5, f"fewer writes than commands ({writes - 1} writes for 5 commands)")

    print("Settings:")
    client.switch_command(by_name["Buzzer"].key, False)
    await expect("Buzzer", eq(False), "buzzer off")
    client.number_command(by_name["Backlight"].key, 5)
    await expect("Backlight", approx(5), "backlight 5")
    await expect("Preset", eq("M0"), "preset M0 (manual setting) shown")
    client.select_command(by_name["Preset"].key, "M3")
    await expect("Preset", eq("M3"), "preset M3 selected")
    await expect("Voltage Setpoint", approx(5.0), "preset recall changed voltage setpoint")
    client.select_command(by_name["Preset"].key, "M0")
    await expect("Preset", eq("M0"), "back to preset M0")
    await expect("Voltage Setpoint", approx(12.0), "M0's own voltage loaded")
    await expect("Current Setpoint", approx(5.0), "M0's own current loaded")
    await expect("Output", eq(False), "output off after the recall of M0")
    client.select_command(by_name["Preset"].key, "M3")
    await expect("Voltage Setpoint", approx(5.0), "and M3 again")
    client.switch_command(by_name["Output"].key, True)
    await expect("Output", eq(True), "output on again")

    print("OVP trip:")
    client.number_command(by_name["OVP Limit"].key, 3.0)
    await expect("OVP Tripped", eq(True), "OVP tripped")
    await expect("Status", eq("OVP"), "status OVP")
    await expect("Output", eq(False), "output switched off by protection")
    client.number_command(by_name["OVP Limit"].key, 62.0)
    await expect("OVP Tripped", eq(False), "OVP cleared")

    print("Keypad unlock (remote control pause):")
    await expect("Keypad Locked", eq(True), "keypad reported locked while polled")
    await expect("Remote Control", eq(True), "HA Remote Control switch on")
    status, _, _ = http("POST", "/api/set?remote=0")
    c.check(status == 200, "web: unlock keypad accepted")
    await expect("Remote Control", eq(False), "HA Remote Control switch off")
    await expect("Status", eq("Front panel"), "status 'Front panel'")
    await expect("Output Voltage", lambda v: isinstance(v, float) and math.isnan(v), "readings unavailable while paused")
    await asyncio.sleep(0.6)  # let a request already in flight finish (response timeout 500 ms)
    st1 = state()
    await asyncio.sleep(4)  # > the simulated 3 s lock release
    st2 = state()
    c.check(st1["paused"] and st2["paused"], "state reports paused")
    c.check(st2["link"]["ok"] + st2["link"]["failed"] == st1["link"]["ok"] + st1["link"]["failed"],
            f"no requests sent to the PSU while paused ({st1['link']['ok']} -> {st2['link']['ok']})")
    status, _, _ = http("POST", "/api/set?remote=1")
    c.check(status == 200, "web: lock keypad accepted")
    await expect("Remote Control", eq(True), "HA Remote Control switch back on")
    await expect("Status", lambda v: v in ("Off", "CV", "CC"), "status back to normal")
    await expect("Keypad Locked", eq(True), "keypad locked again once polling resumes")
    c.check(not state()["paused"], "state no longer paused")
    client.switch_command(by_name["Remote Control"].key, False)
    await expect("Remote Control", eq(False), "HA switch pauses remote control")
    client.number_command(by_name["Voltage Setpoint"].key, 6.5)
    await expect("Remote Control", eq(True), "a write from HA resumes remote control")
    await expect("Voltage Setpoint", approx(6.5), "...and the write is applied")
    http("POST", "/api/set?remote=0")
    await asyncio.sleep(0.5)
    http("POST", "/api/set?voltage=7")
    await asyncio.sleep(1)
    st = state()
    c.check(not st["paused"] and abs(st["output"]["v_set"] - 7.0) < 1e-6, "a write from the web resumes it too")

    print("Check while the keypad is released (released_check):")
    def ok_count():
        return state()["link"]["ok"]

    def failed_count():
        return state()["link"]["failed"]

    async def wait_ok_above(n, timeout):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if ok_count() > n:
                return True
            await asyncio.sleep(0.2)
        return False

    await expect("Released Check", eq("Off"), "Released Check select off by default")
    http("POST", "/api/set?remote=0")
    await asyncio.sleep(0.6)  # a request in flight finishes
    n0, writes0 = ok_count(), sim_log.read_text().count("write")
    await asyncio.sleep(2.5)
    c.check(ok_count() == n0, "check off: nothing sent while released")
    client.select_command(by_name["Released Check"].key, "10s")
    await expect("Released Check", eq("10s"), "HA select sets 10s")
    c.check(state()["link"]["released_check_s"] == 10, "web state shows 10 s")
    c.check(await wait_ok_above(n0, 3), "a check is sent right away")
    await asyncio.sleep(1.5)
    st = state()
    c.check(st["link"]["ok"] == n0 + 1, f"exactly one request per check ({st['link']['ok'] - n0})")
    c.check(st["paused"] and st["online"] and st["detected"], "still released; PSU online and detected")
    await expect("Status", eq("Front panel"), "status stays 'Front panel'")
    await expect("PSU Connected", eq(True), "PSU Connected on")
    c.check(sim_log.read_text().count("write") == writes0, "no writes (no clock sync, no resume)")
    c.check(await wait_ok_above(n0 + 1, 12), "next check one interval later")
    await asyncio.sleep(1.5)
    c.check(ok_count() == n0 + 2, f"still one request per check ({ok_count() - n0} in ~12 s)")
    log_seq = log_lines(0)[0]
    sim.send_signal(signal.SIGUSR1)  # unplug
    await expect("PSU Connected", eq(False), "one failed check marks the PSU offline", timeout=15)
    await expect("Status", eq("Front panel"), "status stays 'Front panel' while offline")
    c.check(state()["paused"], "still released after the failed check")
    c.check(not state()["not_responding"], "one lost reply isn't 'not responding' yet (taking over stays possible)")
    t_fail = time.monotonic()
    while time.monotonic() - t_fail < 9 and not state()["not_responding"]:
        await asyncio.sleep(0.2)
    c.check(state()["not_responding"], f"not responding after a second check ({time.monotonic() - t_fail:.1f} s later)")
    http("POST", "/api/set?released_check=0")
    c.check(not state()["not_responding"], "check off: unknown again, taking over is possible")
    http("POST", "/api/set?released_check=600")
    await asyncio.sleep(1.5)
    c.check(state()["not_responding"], "check every 10 min: asked right away, not responding")
    await asyncio.sleep(6)  # and once more after 5 s: at least the third failure in a row
    warnings = sum("Power supply not responding" in t for t in log_lines(log_seq)[1])
    c.check(warnings == 1, f"logged once per outage ({warnings})")
    sim.send_signal(signal.SIGUSR1)  # plug back in
    await expect("PSU Connected", eq(True), "found again within seconds despite the 10 min interval", timeout=9)
    c.check(not state()["not_responding"], "responding again")
    status, _, _ = http("POST", "/api/set?released_check=5")
    c.check(status == 400, "invalid check interval refused")
    status, _, _ = http("POST", "/api/set?released_check=0")
    c.check(status == 200 and state()["paused"], "web: check off (doesn't resume remote control)")
    await expect("Released Check", eq("Off"), "HA select follows the web UI")
    await asyncio.sleep(0.6)
    n1 = ok_count() + failed_count()
    await asyncio.sleep(11)
    c.check(ok_count() + failed_count() == n1, "check off: no more requests")
    http("POST", "/api/set?remote=1")
    await expect("Status", lambda v: v in ("Off", "CV", "CC"), "take over: normal polling")

    print("Disconnect / reconnect:")
    sim.send_signal(signal.SIGUSR1)
    await expect("PSU Connected", eq(False), "PSU disconnected detected", timeout=10)
    await expect("Output Voltage", lambda v: isinstance(v, float) and math.isnan(v), "sensors unavailable")
    await expect("Status", eq("Disconnected"), "status Disconnected")
    clock_writes = sim_log.read_text().count("write regs 48..53")
    sim.send_signal(signal.SIGUSR1)
    await expect("PSU Connected", eq(True), "PSU reconnected", timeout=10)
    await expect("Output Voltage", approx(0.0), "sensors back")
    await asyncio.sleep(0.5)
    c.check(sim_log.read_text().count("write regs 48..53") > clock_writes, "clock re-synced after reconnect")

    print("Sync clock button:")
    clock_writes = sim_log.read_text().count("write regs 48..53")
    client.button_command(by_name["Sync Clock"].key)
    await asyncio.sleep(1.0)
    c.check(sim_log.read_text().count("write regs 48..53") > clock_writes, "clock written on button press")

    print("Web UI:")
    status, headers, body = http("GET", "/")
    page = gzip.decompress(body).decode() if headers.get("Content-Encoding") == "gzip" else ""
    c.check(status == 200 and "<title>Riden PSU</title>" in page, f"page served gzipped ({len(body)} bytes)")
    st = state()
    c.check(st["online"] and st["info"]["model"] == "RD6030", "state: online, RD6030")
    c.check(st["info"]["v_max"] == 60 and st["info"]["i_max"] == 30, "state: model limits 60 V / 30 A")
    c.check(st["presets"][0] == [5.0, 1.0, 6.0, 2.0], f"state: preset M1 read ({st['presets'][0]})")
    c.check(len(st["presets"]) == 9 and all(p is not None for p in st["presets"]), "state: all 9 presets read")
    c.check(st["m0"] is not None and len(st["m0"]) == 4, f"state: M0 read ({st['m0']})")
    c.check(st["settings"]["backlight"] == 5 and st["settings"]["buzzer"] is False, "state: settings match HA changes")
    c.check(st["dongle"]["version"] == "0.0.0-test" and st["dongle"]["project"] == "test.riden-host",
            f"state: release version ({st['dongle']['version']})")
    c.check('id="ver"' in page and "dversion" in page, "page shows the release version")
    c.check(all(f'id="{i}"' in page for i in ("pchart", "echart", "qchart", "tchart")),
            "page has power, energy, charge and temperature charts")
    c.check(headers.get("Link") == '</llms.txt>; rel="describedby"' and 'rel="describedby"' in page
            and "<noscript>" in page, "page points AI agents to llms.txt (Link header, <link>, <noscript>)")
    for path in ("/llms.txt", "/psu/llms.txt"):
        status, headers, body = http("GET", path)
        text = body.decode()
        c.check(status == 200 and headers.get("Content-Type", "").startswith("text/plain") and text.startswith("# Riden PSU dongle\n\n> "),
                f"{path}: Markdown with title and summary ({len(body)} bytes)")
        base = path.rsplit("/", 1)[0] + "/"
        links = [u for u in re.findall(r"\]\(([^)]+)\)", text) if not u.startswith("http")]
        c.check(len(links) >= 5 and all(http("GET", base + u)[0] == 200 for u in links), f"{path}: its {len(links)} local links all answer")
    c.check("at most 24.00 V" in text and "at most 5.00 A" in text, "llms.txt states the owner's MCP limits")
    c.check("<dt>Probe Temperature</dt>" in page, "measurement label reads 'Probe Temperature'")

    status, _, body = http("POST", "/api/set?voltage=7.5")
    c.check(status == 200 and json.loads(body)["ok"], "POST voltage=7.5 accepted")
    await expect("Voltage Setpoint", approx(7.5), "HA sees the setpoint changed from the web")
    c.check("write reg 8 = 750" in sim_log.read_text(), "raw register value 750 written")

    status, _, body = http("GET", "/api/set?voltage=7")
    c.check(status == 405, f"GET on a control endpoint refused ({status})")
    status, _, body = http("POST", "/api/set?voltage=99")
    c.check(status == 400 and "between 0 and 61.20" in json.loads(body)["error"], "out-of-range voltage refused")
    status, _, body = http("POST", "/api/set?voltage=5&backlight=9")
    c.check(status == 400, "request with one bad parameter refused")

    status, _, _ = http("POST", "/api/set?logo=1&take_out=1&language=1")
    await asyncio.sleep(0.6)
    st = state()["settings"]
    c.check(status == 200 and st["logo"] and st["take_out"] and st["language"] == 1, "PSU menu settings written")
    await expect("Keep Output On At Recall", eq(True), "HA switch follows web change")

    status, _, _ = http("POST", "/api/preset?n=4&v=9.99&i=1.23&ovp=11&ocp=2")
    await asyncio.sleep(0.6)
    c.check("write regs 96..99 = [999, 123, 1100, 200]" in sim_log.read_text(), "preset M4 written in one request")
    c.check(state()["presets"][3] == [9.99, 1.23, 11.0, 2.0], "preset M4 read back")
    http("POST", "/api/set?recall=4")
    await expect("Voltage Setpoint", approx(9.99), "recall M4 from the web")
    await expect("Preset", eq("M4"), "HA preset select shows M4")

    print("OVP/OCP follow the recalled preset:")
    await expect("OVP Limit", approx(11.0), "HA OVP shows M4's 11 V (82/83 still hold M0's)")
    st = state()
    c.check(st["output"]["ovp"] == 11.0 and st["output"]["ocp"] == 2.0, "web shows M4's OVP/OCP")
    status, _, _ = http("POST", "/api/set?ovp=12")
    await asyncio.sleep(0.8)
    log = sim_log.read_text()
    c.check(status == 200 and "write reg 82 = 1200" in log and "write reg 98 = 1200" in log,
            "web OVP change writes 82 and M4's copy")
    st = state()
    c.check(st["output"]["ovp"] == 12.0 and st["presets"][3][2] == 12.0, "web reads back 12 V in force and in M4")
    await expect("OVP Limit", approx(12.0), "HA OVP follows")
    client.number_command(by_name["OCP Limit"].key, 2.5)
    await asyncio.sleep(0.8)
    log = sim_log.read_text()
    c.check("write reg 83 = 250" in log and "write reg 99 = 250" in log, "HA OCP change writes 83 and M4's copy")
    await expect("OCP Limit", approx(2.5), "HA OCP reads back 2.5 A")

    print("Alias path and WiFi API:")
    status, headers, _ = http("GET", "/psu/")
    c.check(status == 200 and headers.get("Content-Encoding") == "gzip", "page also served at /psu/")
    status, _, body = http("GET", "/psu/api/state")
    c.check(status == 200 and json.loads(body)["info"]["model"] == "RD6030", "API also under /psu/api/")
    import urllib.request

    class NoRedirect(urllib.request.HTTPRedirectHandler):
        def redirect_request(self, *args, **kwargs):
            return None

    try:
        urllib.request.build_opener(NoRedirect).open(WEB + "/psu", timeout=5)
        redirect = None
    except urllib.error.HTTPError as e:
        redirect = (e.code, e.headers.get("Location"))
    c.check(redirect == (302, "/psu/"), f"/psu redirects to /psu/ ({redirect})")
    c.check(state()["wifi"] is None, "no WiFi section on the host build")
    status, _, body = http("POST", "/api/wifi?ssid=Lab&password=secretpass")
    c.check(status == 400 and "not available" in json.loads(body)["error"], "WiFi change refused without WiFi")

    print("Write order (output never on at the old voltage):")
    wrong = 0
    for _ in range(25):
        http("POST", "/api/set?output=0")
        http("POST", "/api/set?voltage=12")
        await asyncio.sleep(0.5)
        n0 = len(sim_log.read_text().splitlines())
        http("POST", "/api/set?output=0")
        http("POST", "/api/set?voltage=5&output=1")
        await asyncio.sleep(0.5)
        writes = [ln.split("write ")[1] for ln in sim_log.read_text().splitlines()[n0:] if "write " in ln]
        if "reg 18 = 1" not in writes or "reg 8 = 500" not in writes[: writes.index("reg 18 = 1")]:
            wrong += 1
    c.check(wrong == 0, f"off, then 5 V + on: the voltage is always written first ({wrong} of 25 wrong)")
    for k in range(40):  # faster than the PSU: must merge, not overflow the queue
        http("POST", f"/api/set?voltage={5 + k / 100:.2f}&current=1&output=1")
    await asyncio.sleep(1.5)
    st = state()
    c.check(st["output"]["v_set"] == 5.39 and st["output"]["on"], f"40 quick changes: the last one wins ({st['output']['v_set']} V)")
    http("POST", "/api/set?output=0")
    await asyncio.sleep(0.5)

    print("Poll interval (web):")
    vkey = by_name["Output Voltage"].key
    status, _, _ = http("POST", "/api/link?interval=50")
    c.check(status == 400, "interval below 100 ms refused")
    status, _, _ = http("POST", "/api/link?interval=200")
    c.check(status == 200, "interval 200 ms accepted")
    await asyncio.sleep(0.5)
    st1 = state()
    c.check(st1["link"]["interval_ms"] == 200 and st1["link"]["interval_overridden"]
            and st1["link"]["interval_default_ms"] == 1000, "state shows 200 ms (overridden, default 1000)")
    c.check(st1["online"], "changing only the interval doesn't reconnect")
    n0 = counts.get(vkey, 0)
    await asyncio.sleep(3)
    st2 = state()
    rate = (st2["link"]["ok"] - st1["link"]["ok"]) / 3
    c.check(5 <= rate <= 8, f"PSU polled faster, slow values only once a second ({rate:.1f} requests/s)")
    ha = counts.get(vkey, 0) - n0
    c.check(1 <= ha <= 4, f"Home Assistant still gets ~1 update/s ({ha} in 3 s)")
    c.check(st2["link"]["response_ms"] > 0, f"PSU response time reported ({st2['link']['response_ms']} ms)")

    print("Home Assistant reporting:")
    hkey = by_name["HA Reporting"].key
    await expect("HA Reporting", eq("1s"), "HA Reporting select shows the YAML setting")
    c.check(state()["link"]["ha_report_s"] == 1, "web state shows 1 s")
    status, _, _ = http("POST", "/api/set?ha_report=5")
    c.check(status == 400, "invalid reporting interval refused")
    status, _, _ = http("POST", "/api/set?ha_report=0")
    c.check(status == 200, "web: reporting off accepted")
    await expect("HA Reporting", eq("Off"), "HA select follows the web UI (Off)")
    await expect("Output Voltage", lambda v: isinstance(v, float) and math.isnan(v), "measurements unavailable when off")
    n0 = counts.get(vkey, 0)
    await asyncio.sleep(2.5)
    c.check(counts.get(vkey, 0) == n0, "no measurement updates while off")
    c.check(state()["online"] and state()["output"]["voltage"] is not None, "web UI still gets readings")
    client.select_command(hkey, "10s")
    await expect("Output Voltage", lambda v: isinstance(v, float) and not math.isnan(v), "reporting resumes at once")
    c.check(state()["link"]["ha_report_s"] == 10, "web state follows the HA select (10 s)")
    n0 = counts.get(vkey, 0)
    await asyncio.sleep(4)
    c.check(counts.get(vkey, 0) - n0 == 0, f"no update within 10 s ({counts.get(vkey, 0) - n0} in 4 s)")
    client.select_command(hkey, "1s")
    await expect("HA Reporting", eq("1s"), "back to 1s")

    print("History in RAM (web):")
    status, _, body = http("GET", "/api/history")
    h = json.loads(body)
    c.check(status == 200 and h["step_s"] == 1 and h["size"] >= 5, f"history recorded ({h['size']} samples, 1 s step)")
    ages = [x[0] for x in h["samples"]]
    c.check(ages == sorted(ages, reverse=True) and len(h["samples"][0]) == 9, "samples oldest first, 9 columns")
    st = state()
    last = h["samples"][-1]
    c.check(abs(last[1] - st["output"]["voltage"]) < 0.5 and last[8] == st["output"]["v_in"],
            f"latest sample matches the PSU ({last[1]} V, V in {last[8]})")
    c.check(last[7] == -4, "probe temperature in the history")
    status, _, body = http("GET", f"/api/history?after={h['next'] - 2}&limit=1")
    p = json.loads(body)
    c.check(len(p["samples"]) == 1 and p["next"] == h["next"] - 1 and p["more"], "paging with after/limit")
    status, _, body = http("GET", "/api/history?aggregate=1")
    a = json.loads(body)
    c.check(status == 200 and a["step_s"] == 3 and a["size"] >= 2 and len(a["samples"][0]) == 17,
            f"aggregates recorded ({a['size']} rows, 3 s step)")
    c.check(all(x[lo] <= x[k] <= x[lo + 1] for x in a["samples"] for k, lo in ((1, 9), (2, 11), (3, 13), (8, 15))),
            "aggregates: lowest <= average <= highest")
    http("POST", "/api/set?remote=0")
    await asyncio.sleep(1.5)  # the sample being collected may still land
    n0 = json.loads(http("GET", "/api/history")[2])["size"]
    await asyncio.sleep(3)
    n1 = json.loads(http("GET", "/api/history")[2])["size"]
    c.check(n1 == n0, f"nothing recorded while the keypad is released ({n0} -> {n1})")
    http("POST", "/api/set?remote=1")
    await expect("Remote Control", eq(True), "remote control back on")

    print("Link settings (web):")
    status, _, _ = http("POST", "/api/link?baud=12345")
    c.check(status == 400, "invalid baud rate refused")
    status, _, _ = http("POST", "/api/link?address=2")
    c.check(status == 200, "address 2 accepted")
    await expect("PSU Connected", eq(False), "PSU silent at address 2", timeout=10)
    st = state()
    c.check(st["link"]["address"] == 2 and st["link"]["overridden"], "state shows address 2 (overridden)")

    print("One-click update (web UI and HA update entity):")
    latest_file = sim_log.parent / "latest-release"
    installed_file = sim_log.parent / "latest-release.installed"

    def firmware():
        return state()["firmware"]

    async def wait_firmware(pred, timeout):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            f = firmware()
            if pred(f):
                return f
            await asyncio.sleep(0.2)
        return firmware()

    f = firmware()
    c.check(f["updates"] and f["current"] == "0.0.0-test" and f["latest"] is None,
            f"firmware card enabled, current {f['current']}, nothing checked yet")
    upd, upd_check = by_name["Firmware"], by_name["Update Check"]
    u = states.get(upd.key)
    c.check(u is not None and u.current_version == u.latest_version == "0.0.0-test",
            f"HA update entity shows the installed version before any check ({getattr(u, 'current_version', None)})")
    c.check(getattr(states.get(upd_check.key), "missing_state", True), "HA: Update Check unknown before any check")

    async def ha_check(value):
        for _ in range(20):
            s = states.get(upd_check.key)
            if s is not None and not s.missing_state and s.state == value:
                return True
            await asyncio.sleep(0.25)
        return False

    c.check(state()["ha"] == {"encryption": True, "paired": False, "pairing": None},
            "Home Assistant can pair at any time: no login yet")
    status, _, _ = http("POST", "/api/firmware?install=1")
    c.check(status == 409, "install refused while no newer release is known")
    status, _, _ = http("POST", "/api/firmware?check=1")
    c.check(status == 200, "web: check accepted")
    f = await wait_firmware(lambda f: f["state"] == "none", 5)
    c.check(f["state"] == "none" and not f["check_failed"], "no release file: up to date")
    asked = (sim_log.parent / "latest-release.checks").read_text().splitlines()
    c.check(asked == ["https://updates.invalid/v1/manifest?from=0.0.0-test&board=test-board&model=RD6030&psu=1.47&why=button&ha=no&reset=normal"],
            f"the update server was asked, once, with the PSU seen last ({asked})")
    latest_file.write_text("ERROR\n")  # release server unreachable
    http("POST", "/api/firmware?check=1")
    f = await wait_firmware(lambda f: f["check_failed"], 5)
    c.check(f["check_failed"], "unreachable release server: check_failed (web UI: couldn't reach GitHub)")
    c.check(await ha_check(True), "HA: Update Check shows a problem")
    latest_file.write_text("0.0.1-test\n")
    http("POST", "/api/firmware?check=1")
    f = await wait_firmware(lambda f: f["state"] == "available", 5)
    c.check(f["latest"] == "0.0.1-test" and f["release_url"].endswith("0.0.1-test") and not f["check_failed"],
            f"newer release found ({f['latest']}), check_failed cleared")
    c.check(await ha_check(False), "HA: Update Check OK again")
    ha_state = None
    for _ in range(20):
        ha_state = states.get(upd.key)
        if ha_state is not None and getattr(ha_state, "latest_version", "") == "0.0.1-test":
            break
        await asyncio.sleep(0.25)
    c.check(ha_state is not None and ha_state.latest_version == "0.0.1-test",
            f"HA update entity shows {getattr(ha_state, 'latest_version', None)}")
    status, _, _ = http("POST", "/api/firmware?install=1")
    c.check(status == 200, "web: install accepted (one click)")
    f = await wait_firmware(lambda f: f["state"] == "installing", 3)
    c.check(f["state"] == "installing" and f["progress"] == 50, f"installing, progress {f['progress']} %")
    status, _, _ = http("POST", "/api/firmware?install=1")
    c.check(status == 409, "a second install is refused while installing")
    status, _, _ = http("POST", "/api/factory-reset")
    c.check(status == 409, "factory reset refused while installing")
    f = await wait_firmware(lambda f: f["state"] == "none", 6)
    c.check(f["state"] == "none" and installed_file.exists() and "0.0.1-test" in installed_file.read_text(),
            "the update entity installed the release")

    try:
        await client.disconnect()
    except Exception:  # noqa: BLE001 - the update restarted the device
        pass

    print("Firmware update keeps the remote control mode:")

    def link_total():
        link = state()["link"]
        return link["ok"] + link["failed"]

    async def ota_update(web=False):
        """Install the same firmware over ESPHome OTA or the web page; True once the new process serves."""
        from esphome import espota2

        before = link_total()
        if web:
            status, _, _ = http("POST", "/api/firmware/upload", timeout=60, body=Path(program).read_bytes())
            if status != 200:
                return False
        else:
            rc, _ = await asyncio.to_thread(espota2.run_ota, "127.0.0.1", OTA_PORT, None, program)
            if rc != 0:
                return False
        for _ in range(60):  # the restarted process starts counting requests from 0
            await asyncio.sleep(0.25)
            try:
                if link_total() < before or state()["paused"]:
                    return True
            except Exception:  # noqa: BLE001 - restarting
                pass
        return False

    st = state()
    c.check(not st["paused"], "remote control on before the update")
    c.check(await ota_update(), "OTA update with remote control on")
    await asyncio.sleep(1)
    st = state()
    c.check(not st["paused"] and link_total() > 0, "remote control still on after the update (PSU polled)")
    http("POST", "/api/set?remote=0")
    c.check(state()["paused"], "keypad released before the next update")
    c.check(await ota_update(), "OTA update with the keypad released")
    await asyncio.sleep(1)
    st = state()
    c.check(st["paused"] and link_total() == 0, "keypad still released after the update (nothing polled)")

    print("Firmware upload from the web page:")
    c.check(state()["firmware"]["upload"] is True, "state offers the upload")
    boot = state()["dongle"]["boot"]
    status, _, _ = http("GET", "/api/firmware/upload")
    c.check(status == 405, "GET: 405")
    status, _, raw = http("POST", "/api/firmware/upload")
    c.check(status == 400 and b"octet-stream" in raw, "no file: 400")
    status, _, raw = http("POST", "/api/firmware/upload", body=b"hello")
    c.check(status == 422 and b"not a firmware image" in raw, "a tiny file: 422")
    status, _, raw = http("POST", "/api/firmware/upload", body=b"no firmware " * 20000)
    c.check(status == 422 and b"damaged or not" in raw, "a file that is no firmware: 422")
    f = await wait_firmware(lambda f: f["state"] != "installing", 5)
    c.check(f["state"] != "installing", "...and the dongle is no longer installing")
    image = Path(program).read_bytes()
    with socket.create_connection(("127.0.0.1", int(WEB.rsplit(":", 1)[1]))) as sock:
        sock.sendall(b"POST /api/firmware/upload HTTP/1.1\r\nContent-Type: application/octet-stream\r\n"
                     b"Content-Length: %d\r\n\r\n" % len(image) + image[:300000])
        await asyncio.sleep(0.5)
    f = await wait_firmware(lambda f: f["state"] != "installing", 5)
    c.check(f["state"] != "installing" and state()["dongle"]["boot"] == boot,
            "broken off halfway: given up at the next request, no restart")
    c.check(await ota_update(web=True), "the whole file (through /api/firmware/upload): installed")
    await asyncio.sleep(1)
    st = state()
    c.check(st["dongle"]["boot"] != boot, "...and restarted")
    c.check(st["paused"] and link_total() == 0, "keypad still released after the upload")
    c.check(st["dongle"]["led"]["shows"] == "green", "status LED: steady green while released")

    http("POST", "/api/set?remote=1")
    c.check(not state()["paused"], "remote control on again before a plain restart")

    status, _, _ = http("POST", "/api/set?released_check=600")
    c.check(status == 200, "check every 10 min (to test it is stored)")
    st = state()
    shows = "green, blinking" if st["online"] else "blue"
    c.check(st["dongle"]["led"] == {"shows": shows, "swapped": False}, f"status LED: {shows}, not swapped")
    c.check(st["dongle"]["https"] is None, "https: null on the host build")
    status, _, _ = http("POST", "/api/set?http=0")
    c.check(status == 409, "HTTP can't be turned off over HTTP")
    status, _, _ = http("POST", "/api/set?led_swap=1")
    c.check(status == 200 and state()["dongle"]["led"]["swapped"], "status LED: red and green swapped")
    boot_before = state()["dongle"]["boot"]
    restart_device()
    await asyncio.sleep(1.5)
    st = state()
    c.check(st["dongle"]["boot"] != boot_before, "new boot id after a restart (the web page reloads on it)")
    c.check(st["paused"], "keypad released after a plain restart (the update's saved mode was used up)")
    c.check(st["link"]["released_check_s"] == 600, "released check persisted across restart")
    c.check(st["dongle"]["led"]["swapped"], "swapped status LED persisted across restart")
    c.check(not st["online"], "PSU not found after the restart (address 2)")
    status, _, _ = http("POST", "/api/set?remote=1")
    c.check(status == 200 and not state()["paused"], "web: take over after restart")
    await asyncio.sleep(1.5)
    st = state()
    c.check(st["link"]["address"] == 2 and not st["online"], "address 2 persisted across restart")
    c.check(st["link"]["interval_ms"] == 200, "poll interval persisted across restart")
    c.check(st["link"]["ha_report_s"] == 1, "HA reporting persisted across restart")
    status, _, _ = http("POST", "/api/link?reset=1")
    c.check(status == 200, "reset to YAML link settings")
    for _ in range(40):
        st = state()
        if st["online"]:
            break
        await asyncio.sleep(0.25)
    c.check(st["online"] and st["link"]["address"] == 1 and not st["link"]["overridden"], "back online at address 1")
    c.check(st["link"]["interval_ms"] == 1000 and not st["link"]["interval_overridden"], "poll interval back to 1000 ms")

    print("REST API v1:")
    status, st = api("GET", "status")
    c.check(status == 200 and st["connected"] and st["remote_control"] and st["model"] == "RD6030",
            "GET status: connected RD6030 under remote control")
    status, info = api("GET", "info")
    c.check(status == 200 and info["api_version"] == 1 and info["psu"]["firmware"] == "1.47"
            and info["limits"]["voltage_max"] == 61.2, "GET info: firmware 1.47, accepted range 0-61.2 V")
    c.check(re.fullmatch(r"[0-9A-F]{2}(:[0-9A-F]{2}){5}", info["dongle"]["mac"]) is not None
            and state()["dongle"]["mac"] == info["dongle"]["mac"], f"MAC address in info and state ({info['dongle']['mac']})")
    c.check(info["dongle"]["board"] == state()["dongle"]["board"] == "Test Board", "board name in info and state")
    await expect("Dongle Board", eq("Test Board"), "board name in Home Assistant")
    c.check(all(info["dongle"][k] is None for k in ("chip", "flash", "psram")), "chip, flash and PSRAM: null on the host build")
    c.check(info["dongle"]["temperature"] == state()["dongle"]["temperature"] == 31.3, "dongle temperature in info and state")
    await expect("Dongle Temperature", approx(31.26), "dongle temperature in Home Assistant")
    status, r = api("GET", "certificate")
    c.check(status == 404 and not r["ok"], "GET certificate: 404 without HTTPS")
    c.check(info["dongle"]["memory"] is None and state()["dongle"]["memory"] is None, "memory: null on the host build")
    c.check(info["mcp"] == {"enabled": True, "read_only": False, "max_voltage": 24.0, "max_current": 5.0},
            f"GET info: MCP on, capped at 24 V / 5 A ({info['mcp']})")
    status, r = api("POST", "output", {"voltage": 5, "current": 1, "enabled": True})
    c.check(status == 202 and r == {"ok": True}, "POST output {voltage 5, current 1, enabled}: 202 queued")
    st = None
    for _ in range(30):
        await asyncio.sleep(0.25)
        _, st = api("GET", "status")
        if st["output"]["enabled"] and st["output"]["voltage"] == 5.0:
            break
    c.check(st["setpoint"] == {"voltage": 5.0, "current": 1.0} and st["output"]["mode"] == "CV"
            and st["output"]["current"] == 0.5, f"output on at 5 V, 0.5 A into 10 ohm, CV ({st['output']})")
    status, r = api("POST", "output", {"volts": 5})
    c.check(status == 400 and "unknown field 'volts'" in r["error"], f"unknown field refused ({r['error']})")
    status, r = api("POST", "output", {"current": 99})
    c.check(status == 400 and "current must be between 0 and 30.60" in r["error"], "out-of-range current refused")
    status, r = api("POST", "output", {"current": "x"})
    c.check(status == 400, "non-numeric current refused")
    status, _, raw = http("POST", "/api/v1/output", headers={"Content-Type": "application/x-www-form-urlencoded"})
    c.check(status == 400, "empty POST refused")
    status, _, raw = http("POST", "/api/v1/output?ocp=2.5")
    c.check(status == 202, "query/form parameters work too (ocp=2.5)")
    status, r = api("POST", "presets/9", {"voltage": 3.3, "current": 0.2, "ovp": 4, "ocp": 0.3})
    c.check(status == 202, "POST presets/9")
    for _ in range(30):
        await asyncio.sleep(0.25)
        _, presets = api("GET", "presets")
        if presets[8]["voltage"] == 3.3:
            break
    c.check(presets[8] == {"slot": 9, "voltage": 3.3, "current": 0.2, "ovp": 4.0, "ocp": 0.3},
            f"GET presets: M9 read back ({presets[8]})")
    c.check(len(presets) == 10 and presets[9]["slot"] == 0 and presets[9]["voltage"] is not None,
            f"GET presets: M0 last ({presets[9]})")
    status, _ = api("POST", "presets/10", {})
    c.check(status == 404, "preset slot 10: 404")
    status, r = api("GET", "history?limit=3")
    c.check(status == 200 and len(r["samples"]) <= 3, "GET history (paged)")
    for _ in range(20):  # the dongle was restarted above: the first aggregate takes 3 s
        status, r = api("GET", "history?aggregate=1")
        if r["samples"]:
            break
        await asyncio.sleep(0.5)
    c.check(status == 200 and r["step_s"] == 3 and r["samples"] and len(r["samples"][-1]) == 17,
            "GET history (aggregates)")
    status, _ = api("GET", "output")
    c.check(status == 405, "GET on a write route: 405")
    status, _ = api("POST", "output", {"voltage": 5}, headers={"Origin": "http://evil.example", "Host": "evil.example"})
    c.check(status == 403, "browser request from another site: 403")
    status, _ = api("POST", "output", {"voltage": 5},
                    headers={"Origin": "http://rebind.example:18080", "Host": "rebind.example:18080"})
    c.check(status == 403, "DNS rebinding (same-origin, foreign name): 403")
    status, _ = api("POST", "output", {"voltage": 5},
                    headers={"Origin": "http://127.0.0.1:18080", "Host": "127.0.0.1:18080"})
    c.check(status == 202, "browser request addressed to the dongle itself: allowed")

    print("MCP server:")
    status, h, r = mcp("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                      "clientInfo": {"name": "t", "version": "1"}})
    c.check(status == 200 and r["result"]["protocolVersion"] == "2025-06-18"
            and r["result"]["serverInfo"]["name"] == "riden-dongle", "2025-06-18 initialize")
    status, _, r = mcp("notifications/initialized", rpc_id=None)
    c.check(status == 202 and r is None, "notification: 202, no body")
    _, _, r = mcp("tools/list")
    names = [t["name"] for t in r["result"]["tools"]]
    c.check(names == ["get_status", "set_output", "set_protection", "list_presets", "save_preset",
                      "recall_preset", "get_history", "set_remote_control"], f"tools/list: {len(names)} tools")
    err, text, sc = tool("get_status")
    c.check(not err and sc["status"]["output"]["voltage"] == 5.0 and sc["limits"]["voltage_max"] == 24.0,
            "get_status: 5 V, limit shown as 24 V (MCP cap)")
    err, text, _ = tool("set_output", {"voltage": 30})
    c.check(err and "MCP limit of 24 V" in text, f"set_output 30 V refused by the cap ({text})")
    err, text, _ = tool("set_output", {"voltage": 6, "current": 0.8})
    c.check(not err and text.startswith("Queued: voltage 6.00 V, current 0.80 A."), f"set_output 6 V ({text[:40]}...)")
    for _ in range(30):
        await asyncio.sleep(0.25)
        _, _, sc = tool("get_status")
        if sc["status"]["output"]["voltage"] == 6.0:
            break
    c.check(sc["status"]["output"]["voltage"] == 6.0 and sc["status"]["output"]["current"] == 0.6,
            "...applied: 6 V, 0.6 A")
    err, text, sc = tool("list_presets")
    c.check(not err and sc["presets"][8]["voltage"] == 3.3, "list_presets")
    err, text, sc = tool("get_history", {"minutes": 5, "points": 4})
    c.check(not err and sc["columns"][1] == "voltage" and 1 <= len(sc["rows"]) <= 4,
            f"get_history: {len(sc['rows'])} row(s) of {sc['samples']} samples")
    err, text, _ = tool("set_output", {"ovp": 5})
    c.check(err and "unknown argument 'ovp'" in text, "unknown argument refused")
    # 2026-07-28: stateless requests with _meta and mirrored headers.
    status, _, r = mcp("server/discover", modern=True)
    c.check(status == 200 and r["result"]["supportedVersions"][0] == "2026-07-28"
            and r["result"]["resultType"] == "complete", "2026-07-28 server/discover")
    err, text, sc = tool("get_status", modern=True)
    c.check(not err and sc["status"]["connected"], "2026-07-28 tools/call get_status")
    status, _, r = mcp("tools/list", modern=True, headers={"Mcp-Method": "tools/call"})
    c.check(status == 400 and r["error"]["code"] == -32020, "Mcp-Method mismatch: 400, -32020")
    status, h, _ = http("GET", "/mcp")
    c.check(status == 405 and h.get("Allow") == "POST", "GET /mcp: 405 (no SSE stream)")
    status, _, r = mcp("tools/list", path="/psu/mcp")
    c.check(status == 200 and len(r["result"]["tools"]) == 8, "also at /psu/mcp")
    status, _, _ = mcp("tools/list", headers={"Origin": "http://evil.example", "Host": "evil.example"})
    c.check(status == 403, "MCP from a foreign web page: 403")

    print("REST API and MCP switches (web):")

    async def switch(query):
        status, _, raw = http("POST", "/api/set?" + query)
        await asyncio.sleep(0.4)
        return status, json.loads(raw).get("error", ""), state()["services"]

    status, _, sv = await switch("mcp_read_only=1&mcp_max_voltage=12.5&mcp_max_current=")
    c.check(status == 200 and sv["mcp"] == {"enabled": True, "read_only": True, "max_voltage": 12.5, "max_current": None},
            f"MCP read only, at most 12.5 V, no current limit ({sv['mcp']})")
    _, _, r = mcp("tools/list")
    c.check([t["name"] for t in r["result"]["tools"]] == ["get_status", "list_presets", "get_history"], "only the reading tools are left")
    c.check("error" in mcp("tools/call", {"name": "set_output", "arguments": {"voltage": 1}})[2], "set_output is refused")
    await switch("mcp_read_only=0")
    err, text, _ = tool("set_output", {"voltage": 13})
    c.check(err and "12.5 V" in text, "13 V refused with the new limit")
    status, error, _ = await switch("mcp_max_voltage=0")
    c.check(status == 400 and "empty for no limit" in error, "a limit of 0: 400")
    status, _, sv = await switch("mcp=0")
    c.check(sv["mcp"]["enabled"] is False and http("POST", "/mcp", body={})[0] == 404, "MCP off: /mcp answers 404")
    c.check(api("GET", "status")[0] == 200 and api("GET", "info")[1]["mcp"]["enabled"] is False, "the REST API still works and says so")
    status, _, sv = await switch("rest_api=0")
    codes = [http("GET", p)[0] for p in ("/api/v1/", "/api/v1/status", "/psu/api/v1/info")] + [http("POST", "/api/v1/output", body={"enabled": False})[0]]
    c.check(sv["rest_api"] is False and codes == [404] * 4, f"REST API off: 404 ({codes})")
    c.check(http("GET", "/api/info")[0] == 200 and "error" in json.loads(http("GET", "/api/v1/certificate")[2]),
            "the page keeps its own info and the certificate link")
    c.check(b"turned off both" in http("GET", "/llms.txt")[2], "llms.txt tells agents that both are off")
    http("POST", "/api/reboot")
    await asyncio.sleep(1.5)
    restart_device()
    await asyncio.sleep(1.5)
    sv = state()["services"]
    c.check(sv == {"rest_api": False, "mcp": {"enabled": False, "read_only": False, "max_voltage": 12.5, "max_current": None}},
            f"all of it is kept over a restart ({sv})")
    _, _, sv = await switch("rest_api=1&mcp=1&mcp_max_voltage=24&mcp_max_current=5")
    c.check(sv["rest_api"] and sv["mcp"]["enabled"] and api("GET", "status")[0] == 200 and mcp("tools/list")[0] == 200, "both on again")
    http("POST", "/api/set?remote=1")
    for _ in range(40):
        if state()["online"]:
            break
        await asyncio.sleep(0.25)
    err, text, _ = tool("set_remote_control", {"enabled": False})
    c.check(not err, "set_remote_control false (keypad released)")
    await asyncio.sleep(1.5)
    err, text, sc = tool("get_status")
    c.check(not sc["status"]["remote_control"] and text.startswith("Remote control is off"),
            "get_status tells the AI that remote control is off")
    err, text, _ = tool("set_output", {"enabled": False})
    c.check(err and "remote control is off" in text, "writes refused while released")
    err, text, _ = tool("set_remote_control", {"enabled": True})
    for _ in range(40):
        await asyncio.sleep(0.25)
        _, st = api("GET", "status")
        if st["connected"]:
            break
    c.check(st["connected"] and st["remote_control"], "set_remote_control true: polling again")
    status, _ = api("POST", "output", {"enabled": False})
    for _ in range(30):
        await asyncio.sleep(0.25)
        _, st = api("GET", "status")
        if not st["output"]["enabled"]:
            break
    c.check(status == 202 and st["output"]["enabled"] is False and st["output"]["mode"] == "OFF", "output off via the API")

    print("Setup mode (hotspot with the public password):")
    from aioesphomeapi import APIClient as _SetupClient

    sc = _SetupClient("127.0.0.1", API_PORT, None)
    for _ in range(50):
        try:
            await sc.connect(login=True)
            break
        except Exception:  # noqa: BLE001 - the device may still be starting
            await asyncio.sleep(0.2)
    s_ents, _ = await sc.list_entities_services()
    s_by = {e.name: e for e in s_ents}
    s_states = {}
    sc.subscribe_states(lambda st: s_states.__setitem__(st.key, st))

    def s_value(name):
        st = s_states.get(s_by[name].key)
        return None if st is None else st.state

    async def s_wait(pred, timeout=8.0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if pred():
                return True
            await asyncio.sleep(0.2)
        return pred()

    def toggle_setup():
        sc.button_command(s_by["Test Setup Mode"].key)

    print("Presets recalled on the PSU's keypad (register 19 doesn't follow):")

    async def preset_shown(want):
        # (page, REST API, Home Assistant), once they agree with `want`; HA None = "unknown"
        got = None
        for _ in range(40):
            await asyncio.sleep(0.2)
            s = s_states.get(s_by["Preset"].key)
            got = (state()["output"]["preset"], api("GET", "status")[1]["preset"],
                   None if s is None or s.missing_state else s.state)
            if got == (want, want, None if want is None else f"M{want}"):
                return True, got
        return False, got

    async def on_keypad(*actions):
        api("POST", "remote", {"enabled": False})
        await asyncio.sleep(0.5)
        for sig in actions:
            sim.send_signal(signal.SIGRTMIN + sig)
            await asyncio.sleep(0.2)
        released = state()["output"]["preset"]
        api("POST", "remote", {"enabled": True})
        return released

    def regs_written(text):
        return text in sim_log.read_text()

    api("POST", "presets/6", {"voltage": 5, "current": 2, "ovp": 8, "ocp": 3})
    api("POST", "presets/4", {"voltage": 5, "current": 0.1, "ovp": 7, "ocp": 1})
    await asyncio.sleep(1)
    api("POST", "presets/4/recall")
    ok, got = await preset_shown(4)
    c.check(ok, f"M4 recalled by the dongle {got}")
    c.check(await on_keypad() is None, "preset not claimed while the keypad is released")
    ok, got = await preset_shown(4)
    c.check(ok, f"keypad not used: still M4 {got}")
    await on_keypad(6)
    ok, got = await preset_shown(6)
    c.check(ok, f"M6 on the keypad, register 19 says 4: M6 {got}")
    c.check(state()["output"]["ovp"] == 8.0, "the limits shown are M6's")
    api("POST", "output", {"ovp": 9})
    await asyncio.sleep(1)
    c.check(regs_written("write reg 82 = 900") and regs_written("write reg 106 = 900")
            and not regs_written("write reg 98 = 900"), "a new OVP limit goes to M6, not to M4")
    api("POST", "output", {"voltage": 6})
    await asyncio.sleep(1.5)
    ok, got = await preset_shown(6)
    c.check(ok, f"voltage changed over WiFi: still M6 {got}")
    await on_keypad(4)
    ok, got = await preset_shown(4)
    c.check(ok, f"M4 on the keypad {got}")
    await on_keypad(6, 10)
    ok, got = await preset_shown(0)
    c.check(ok, f"M6, then 5.10 V by hand: M0, the manual setting {got}")
    api("POST", "presets/4/recall")
    ok, got = await preset_shown(4)
    c.check(ok, f"recalled by the dongle again {got}")
    api("POST", "presets/0/recall")
    ok, got = await preset_shown(0)
    c.check(ok, f"back to M0 {got}")
    await on_keypad(7)  # as M2, M3, M5 and M8: factory values
    ok, got = await preset_shown(None)
    c.check(ok, f"several presets with these values: unknown {got}")
    api("POST", "presets/4/recall")
    ok, got = await preset_shown(4)
    c.check(ok, f"known again after a recall {got}")

    st = state()
    c.check(not st["paused"] and st["online"] and st["setup_mode"] is False, "starts under remote control, not in setup mode")
    toggle_setup()
    c.check(await s_wait(lambda: s_value("Status") == "Setup mode"), f"Status shows 'Setup mode' ({s_value('Status')})")
    c.check(await s_wait(lambda: s_value("Remote Control") is False), "keypad released (Remote Control off)")
    status, _, raw = http("GET", "/api/state")
    st = json.loads(raw)
    c.check(status == 200 and st["setup_mode"] is True and st["paused"] is True, "/api/state answers, setup_mode: true")
    c.check(st["info"]["model"] is None and st["output"]["voltage"] is None and st["info"]["serial"] is None
            and all(p is None for p in st["presets"]), "...without any PSU data (model, readings, serial, presets)")
    c.check(st["firmware"]["latest"] is None, "...and without firmware details")
    status, _, raw = http("GET", "/")
    c.check(status == 200 and gzip.decompress(raw).startswith(b"<!DOCTYPE html>"), "the page itself still loads (WiFi and hotspot settings)")
    for method, path in [("POST", "/api/set?output=1"), ("POST", "/api/preset?n=1&v=1&i=1&ovp=2&ocp=2"),
                         ("POST", "/api/link?interval=500"), ("GET", "/api/history"), ("POST", "/api/firmware?check=1"),
                         ("POST", "/api/firmware/upload"),
                         ("POST", "/api/factory-reset"),
                         ("GET", "/llms.txt"), ("GET", "/api/v1/status"), ("POST", "/api/v1/output?enabled=true"), ("GET", "/psu/api/v1/info")]:
        status, _, raw = http(method, path)
        c.check(status == 403 and b"setup mode" in raw, f"{method} {path}: 403 setup mode")
    status, _, r = mcp("tools/list")
    c.check(status == 403, "MCP: 403")
    status, _, raw = http("POST", "/api/wifi?ap_password=short")
    c.check(status == 400, "WiFi/hotspot settings stay usable (a bad value gets 400, not 403)")
    status, _, _ = http("GET", "/api/logs")
    c.check(status == 403, "the log is blocked too (it shows PSU readings)")
    writes0 = sim_log.read_text().count("write")
    sc.number_command(s_by["Voltage Setpoint"].key, 7.0)
    sc.switch_command(s_by["Output"].key, True)
    sc.switch_command(s_by["Remote Control"].key, True)
    sc.button_command(s_by["Sync Clock"].key)
    await asyncio.sleep(2.5)
    c.check(sim_log.read_text().count("write") == writes0, "HA writes (setpoint, output, clock) reach nothing")
    c.check(s_value("Remote Control") is False, "HA can't turn remote control back on")
    toggle_setup()
    c.check(await s_wait(lambda: s_value("Remote Control") is True), "leaving setup mode: remote control on again, as before")
    ok_ = await s_wait(lambda: state()["online"] and not state()["setup_mode"] and state()["output"]["voltage"] is not None)
    c.check(ok_ and s_value("Status") in ("Off", "CV", "CC"), f"readings back, Status {s_value('Status')}")
    status, _ = api("GET", "status")
    c.check(status == 200, "REST API answers again")

    # From a released keypad: setup mode then reads the PSU only every setup_check (3 s here).
    http("POST", "/api/set?remote=0")
    await s_wait(lambda: state()["paused"])
    await asyncio.sleep(1.0)
    ok0 = state()["link"]["ok"]
    toggle_setup()
    await asyncio.sleep(10)
    toggle_setup()
    await asyncio.sleep(0.5)
    st = state()
    n = st["link"]["ok"] - ok0
    c.check(2 <= n <= 5, f"while in setup mode: {n} PSU reads in 10 s (one check every 3 s, no polling)")
    c.check(st["paused"] and not st["setup_mode"], "it started released, so it stays released afterwards")
    http("POST", "/api/set?remote=1")
    await s_wait(lambda: state()["online"] and not state()["paused"])

    print("Own password, on a dongle already in use:")
    st = state()
    c.check(st["hotspot"] == {"own_password": False, "active": False}, f"default: public setup password ({st['hotspot']})")
    c.check(st["access"] == {"managed": True, "password_missing": False, "login": False},
            f"not locked, no login, the page can ask for a password ({st['access']})")
    c.check(st["ha"]["pairing"] is None, "Home Assistant can pair at any time")
    status, _, _ = http("POST", "/api/ha-pairing")
    c.check(status == 409, "opening the pairing: 409, it isn't closed")
    for bad, why in [("short", "too short"), ("ridenpsu", "the public password"), ("x" * 64, "too long")]:
        status, _, raw = http("POST", "/api/wifi?ap_password=" + bad)
        c.check(status == 400, f"refused: {why}")
    status, _, raw = http("POST", "/api/wifi?ap_password_reset=1")
    c.check(status == 400 and b"only be changed" in raw, "removing the password: refused")
    await sc.disconnect()
    restart_device()
    await asyncio.sleep(1.5)
    c.check(state()["access"]["password_missing"] is False, "still not locked after a restart")
    for _ in range(40):
        st = state()
        if st["online"]:
            break
        await asyncio.sleep(0.25)
    if st["paused"]:
        http("POST", "/api/set?remote=1")
        for _ in range(40):
            if state()["online"] and not state()["paused"]:
                break
            await asyncio.sleep(0.25)

    print("Debug log and reboot (web):")
    status, _, raw = http("GET", "/api/logs")
    logs = json.loads(raw)
    texts = [t for _, _, t in logs["lines"]]
    c.check(status == 200 and len(texts) > 0, f"GET /api/logs: {len(texts)} line(s), more={logs['more']}")
    c.check(any("[riden" in t for t in texts) and not any("\x1b" in t for t in texts),
            "lines are the component log, without colour codes")
    nxt = logs["next"]
    while logs["more"]:
        _, _, raw = http("GET", f"/api/logs?after={nxt}")
        logs = json.loads(raw)
        nxt = logs["next"]
    http("POST", "/api/set?buzzer=1")  # something that logs
    await asyncio.sleep(1.5)
    _, _, raw = http("GET", f"/api/logs?after={nxt}")
    new = json.loads(raw)
    c.check(len(new["lines"]) > 0 and all(seq > nxt for seq, _, _ in new["lines"]), f"after=<seq>: only new lines ({len(new['lines'])})")
    status, _, _ = http("GET", "/api/reboot")
    c.check(status == 405, "GET /api/reboot: 405")
    boot_before = state()["dongle"]["boot"]
    status, _, _ = http("POST", "/api/reboot")
    c.check(status == 200, "POST /api/reboot: 200")
    gone = False
    for _ in range(20):
        await asyncio.sleep(0.25)
        try:
            state()
        except Exception:  # noqa: BLE001 - the process exited (host builds exit on restart)
            gone = True
            break
    c.check(gone, "the dongle rebooted (the host build's process ended)")
    restart_device()
    await asyncio.sleep(1.5)
    c.check(state()["dongle"]["boot"] != boot_before, "back up with a new boot id")
    http("POST", "/api/set?remote=1")
    for _ in range(40):
        if state()["online"] and not state()["paused"]:
            break
        await asyncio.sleep(0.25)

    print("Factory reset (web):")
    http("POST", "/api/set?ha_report=10&released_check=60&rest_api=0&mcp=0")
    http("POST", "/api/link?interval=500")
    http("POST", "/api/wifi?ap_password=bench-psu-42")
    LOGIN["value"] = login("bench-psu-42")  # the login is on from now, until the reset
    await asyncio.sleep(0.5)

    def stored():
        st = state()
        return (st["link"]["ha_report_s"], st["link"]["released_check_s"], st["link"]["interval_ms"],
                st["hotspot"]["own_password"])

    c.check(stored() == (10, 60, 500, True), f"settings changed {stored()}")
    status, _, _ = http("GET", "/api/factory-reset")
    await asyncio.sleep(1.0)
    c.check(status == 405 and stored() == (10, 60, 500, True), "GET /api/factory-reset: 405, nothing erased")
    writes0 = sim_log.read_text().count("write")
    status, _, _ = http("POST", "/api/factory-reset")
    c.check(status == 200, "POST /api/factory-reset: 200")
    gone = False
    for _ in range(20):
        await asyncio.sleep(0.25)
        try:
            state()
        except Exception:  # noqa: BLE001 - the process exited (host builds exit on restart)
            gone = True
            break
    c.check(gone, "the dongle restarted")
    c.check(sim_log.read_text().count("write") == writes0, "nothing written to the PSU")
    restart_device()
    LOGIN["value"] = None
    await asyncio.sleep(1.5)
    now = stored()
    c.check(now[0] != 10 and now[1] == 0 and now[2] != 500 and now[3] is False, f"back to the defaults {now}")
    c.check(state()["services"]["rest_api"] and state()["services"]["mcp"]["enabled"], "REST API and MCP are on again")
    http("POST", "/api/set?remote=1")
    for _ in range(40):
        if state()["online"] and not state()["paused"]:
            break
        await asyncio.sleep(0.25)

    print("Other RD60xx models (HA limits follow the model):")
    from aioesphomeapi import APIClient as _Client
    from aioesphomeapi import NumberInfo

    async def number_limits():
        cl = _Client("127.0.0.1", API_PORT, None)
        for _ in range(50):
            try:
                await cl.connect(login=True)
                break
            except Exception:  # noqa: BLE001 - restarting
                await asyncio.sleep(0.2)
        ents, _ = await cl.list_entities_services()
        await cl.disconnect()
        return {e.name: (round(e.max_value, 4), round(e.step, 4)) for e in ents if isinstance(e, NumberInfo)}

    lim = await number_limits()
    c.check(lim.get("Current Setpoint") == (30.6, 0.01) and lim.get("Voltage Setpoint") == (61.2, 0.01)
            and lim.get("OVP Limit") == (66.0, 0.01), f"RD6030 limits in HA: {lim.get('Voltage Setpoint')} V, {lim.get('Current Setpoint')} A")
    c.check(lim.get("Backlight") == (5, 1), "backlight keeps its fixed range")
    sim.send_signal(signal.SIGUSR2)  # an RD6006 is plugged in instead
    sim.send_signal(signal.SIGUSR1)  # unplug ...
    for _ in range(40):
        if not state()["online"]:
            break
        await asyncio.sleep(0.25)
    sim.send_signal(signal.SIGUSR1)  # ... and plug in
    for _ in range(60):
        st = state()
        if st["online"] and st["info"]["model"] == "RD6006" and st["output"]["i_set"] is not None:
            break
        await asyncio.sleep(0.25)
    c.check(st["info"]["model"] == "RD6006", f"RD6006 detected ({st['info']['model']})")
    status, _, _ = http("POST", "/api/set?current=1.234")
    c.check(status == 200, "web: 1.234 A accepted (RD6006 has 1 mA steps)")
    for _ in range(20):
        await asyncio.sleep(0.25)
        if "write reg 9 = 1234" in sim_log.read_text():
            break
    c.check("write reg 9 = 1234" in sim_log.read_text(), "RD6006 scaling: 1.234 A written as raw 1234")
    await asyncio.sleep(1.5)
    st = state()
    c.check(st["output"]["i_set"] is not None and abs(st["output"]["i_set"] - 1.234) < 1e-6,
            f"...and read back as {st['output']['i_set']} A")
    restart_device()
    await asyncio.sleep(1.5)
    lim = await number_limits()
    c.check(lim.get("Current Setpoint") == (6.12, 0.001) and lim.get("OCP Limit") == (6.6, 0.001),
            f"after a restart HA gets RD6006 limits from boot: {lim.get('Current Setpoint')} A")
    c.check(lim.get("Voltage Setpoint") == (61.2, 0.01), "RD6006 voltage limit 61.2 V, 0.01 V steps")
    c.check("Last PSU seen: RD6006" in (sim_log.parent / "device.log").read_text(), "the model was remembered")
    return c.failures


def fnv1(text):
    h = 2166136261
    for b in text.encode():
        h = ((h * 16777619) & 0xFFFFFFFF) ^ b
    return h


def run_update_tests(workdir: Path, device) -> int:
    """The checks the dongle makes by itself. A minute takes 0.4 s here, the regular checks come every 5 s."""
    c = Checker()
    latest, checks = workdir / "latest-release", workdir / "latest-release.checks"

    def asked(count, timeout):
        """Waits for that many checks: [(the update server or github, the parameters), ...]"""
        end = time.monotonic() + timeout
        while True:
            urls = [urllib.parse.urlsplit(u) for u in (checks.read_text().splitlines() if checks.exists() else [])]
            if len(urls) >= count or time.monotonic() > end:
                return [({"updates.invalid": "server", "github.invalid": "github"}[u.hostname], dict(urllib.parse.parse_qsl(u.query)))
                        for u in urls]
            time.sleep(0.1)

    def firmware():
        time.sleep(1.2)  # refreshed once a second
        return state()["firmware"]

    print("Automatic checks, the update server is down:")
    LOGIN["value"] = None
    checks.unlink(missing_ok=True)
    latest.write_text("SERVER DOWN\n")
    device.start(in_use=True, clear=True, checks="400,5000")
    a = asked(1, 10)
    c.check(len(a) == 1 and a[0][0] == "server" and a[0][1]["why"] == "start" and a[0][1]["reset"] == "normal", f"after the start: {a}")
    f = firmware()
    c.check(f["check_failed"] and f["automatic"], "it failed")
    a = asked(2, 5)
    c.check(a[-1] == ("github", {}), f"the retry asks GitHub, and says nothing ({a[-1]})")
    c.check(not firmware()["check_failed"], "that works: no problem shown")
    a = asked(3, 7)
    c.check(a[-1][0] == "server" and a[-1][1]["why"] == "timer" and "reset" in a[-1][1], f"the next regular check asks the server again ({a[-1]})")
    asked(4, 5)
    print("The update server is back:")
    latest.write_text("0.0.0-test\n")
    a = asked(5, 7)
    c.check(a[-1][0] == "server" and "reset" in a[-1][1], "it still hears about the last start")
    a = asked(6, 7)
    c.check(a[-1][0] == "server" and a[-1][1]["why"] == "timer" and "reset" not in a[-1][1], f"but only once ({a[-1]})")
    c.check((a[-1][1]["model"], a[-1][1]["psu"]) == ("unknown", "unknown"), "PSU unknown: not read since the factory reset")
    http("POST", "/api/set?remote=1")
    end = time.monotonic() + 10
    while (model := (state()["info"]["model"], state()["info"]["firmware"]))[1] is None and time.monotonic() < end:
        time.sleep(0.2)
    c.check(None not in model, f"now it is read: {model}")
    c.check(set().union(*(p for _, p in a)) == {"from", "board", "model", "psu", "why", "ha", "reset"}, "nothing else is sent")
    print("Automatic checks off:")
    c.check(http("POST", "/api/set?auto_check=0")[0] == 200 and firmware()["automatic"] is False, "turned off")
    n = len(asked(0, 0))
    time.sleep(6)
    c.check(len(asked(0, 0)) == n, "no check any more")
    http("POST", "/api/firmware?check=1")
    a = asked(n + 1, 3)
    c.check(len(a) == n + 1 and a[-1] == ("github", {}), "Check now asks GitHub, and says nothing")
    latest.write_text("ERROR\n")
    http("POST", "/api/firmware?check=1")
    asked(n + 2, 3)
    c.check(firmware()["check_failed"], "a failed one shows")
    time.sleep(3)
    c.check(len(asked(0, 0)) == n + 2, "and isn't repeated")
    device.start(in_use=False)
    for _ in range(60):
        try:
            state()
            break
        except OSError:
            time.sleep(0.1)
    c.check(firmware()["automatic"] is False, "still off after a restart")
    time.sleep(5)
    c.check(len(asked(0, 0)) == n + 2, "no check after the restart either")
    latest.write_text("0.0.0-test\n")
    http("POST", "/api/set?auto_check=1")
    a = asked(n + 3, 4)
    c.check(a[-1][0] == "server" and a[-1][1]["why"] == "start" and firmware()["automatic"], "turned on: it asks again")
    c.check((a[-1][1]["model"], a[-1][1]["psu"]) == model and state()["info"]["model"] is None,
            f"PSU {model[0]}, firmware {model[1]}: remembered over the restart, not read since")
    device.start(in_use=False, checks="")
    return c.failures


async def run_login_tests(sim_log: Path, device) -> int:
    """The password as login, and Home Assistant's pairing. `device`: stop(), start(in_use, prefs)."""
    from aioesphomeapi import APIClient

    c = Checker()
    prefs = device.prefs_file
    zero_key = base64.b64encode(bytes(32)).decode()

    async def up():
        for _ in range(60):
            try:
                status, _, _ = http("GET", "/api/state")
                return status
            except OSError:
                await asyncio.sleep(0.1)
        return None

    async def ha(key=None, set_key=None):
        """Connects like Home Assistant; "ok", or the kind of error."""
        client = APIClient("127.0.0.1", API_PORT, None, noise_psk=key)
        try:
            await asyncio.wait_for(client.connect(login=True), 6)
            await client.device_info()
            if set_key is not None and not await client.noise_encryption_set_key(set_key):
                return "key refused"
            return "ok"
        except Exception as e:  # noqa: BLE001
            return type(e).__name__
        finally:
            try:
                await client.disconnect(force=True)
            except Exception:  # noqa: BLE001
                pass

    print("New dongle: locked until it has a password:")
    LOGIN["value"] = None
    device.start(in_use=False, clear=True)
    c.check(await up() == 200, "the page's state answers without a login")
    st = state()
    c.check(st["setup_mode"] is True and st["access"] == {"managed": True, "password_missing": True, "login": False},
            f"setup mode, password missing ({st['access']})")
    status, _, raw = http("GET", "/")
    c.check(status == 200 and gzip.decompress(raw).startswith(b"<!DOCTYPE html>"), "the page loads")
    writes0 = sim_log.read_text().count("write")
    for method, path in [("POST", "/api/set?output=1"), ("POST", "/api/v1/output?enabled=true"), ("GET", "/api/v1/status"),
                         ("GET", "/api/logs"), ("POST", "/api/factory-reset"), ("POST", "/api/firmware/upload"),
                         ("POST", "/api/ha-pairing")]:
        status, _, raw = http(method, path)
        c.check(status == 403 and b"choose a password" in raw, f"{method} {path}: 403, choose a password first")
    status, _, _ = mcp("tools/list")
    c.check(status == 403, "MCP: 403")
    c.check(await ha() != "ok", "Home Assistant can't connect without a key")
    c.check(await ha(zero_key) != "ok", "...nor with the empty key")
    device.start(in_use=True)  # e.g. it was given a WiFi network before its next start
    c.check(await up() == 200 and state()["access"]["password_missing"] is True, "still locked after a restart, with WiFi set up")
    c.check(sim_log.read_text().count("write") == writes0, "nothing was written to the PSU")

    print("Setting the password:")
    status, _, raw = http("POST", "/api/wifi?ap_password=bench-psu-42")
    c.check(status == 200 and b"bench-psu-42" not in raw, "password accepted, not shown back")
    await asyncio.sleep(0.3)
    paths = [("GET", "/"), ("GET", "/psu/"), ("GET", "/api/state"), ("GET", "/api/v1/status"), ("GET", "/llms.txt"),
             ("POST", "/api/set?output=1"), ("POST", "/api/v1/output?enabled=true"), ("POST", "/api/ha-pairing"),
             ("POST", "/api/wifi?ap_password=other-psu-42")]
    for what, value in [("without a login", None), ("with a wrong password", login("bench-psu-43")),
                        ("with the setup password", login("ridenpsu")), ("with another user", login("bench-psu-42", "root")),
                        ("with an empty password", login(""))]:
        LOGIN["value"] = value
        codes = {path: http(method, path)[0] for method, path in paths}
        c.check(set(codes.values()) == {401}, f"every page {what}: 401 {'' if set(codes.values()) == {401} else codes}")
    LOGIN["value"] = None
    status, h, _ = http("GET", "/")
    c.check(h.get("WWW-Authenticate", "").startswith("Basic"), "the browser is told to ask for the login")
    status, _, _ = http("POST", "/mcp", body={"jsonrpc": "2.0", "id": 1, "method": "tools/list"})
    c.check(status == 401, "MCP: 401")
    status, _, _ = http("POST", "/api/firmware/upload", body=b"x" * 200000)
    c.check(status == 401, "firmware upload: 401")
    LOGIN["value"] = login("bench-psu-42")
    st = state()
    c.check(st["access"] == {"managed": True, "password_missing": False, "login": True} and not st["setup_mode"],
            f"with the login: open, setup mode over ({st['access']})")
    status, _ = api("GET", "status")
    c.check(status == 200, "REST API with the login: 200")
    status, _, r = mcp("tools/list")
    c.check(status == 200 and "result" in r, "MCP with the login: 200")
    c.check("bench-psu-42" not in json.dumps(st) and "bench-psu-42" not in http("GET", "/api/logs")[2].decode(),
            "the password is neither in the state nor in the log")
    device.start(in_use=False)
    await up()
    c.check(state()["access"]["login"] is True, "stored: the login is still on after a restart")
    status, _, _ = http("POST", "/api/wifi?ap_password_reset=1")
    c.check(status == 400, "it can't be removed")
    status, _, _ = http("POST", "/api/wifi?ap_password=other-psu-42")
    await asyncio.sleep(0.3)
    old = http("GET", "/api/state")[0]
    LOGIN["value"] = login("other-psu-42")
    c.check(status == 200 and old == 401 and http("GET", "/api/state")[0] == 200, "changed: only the new one works")

    print("Home Assistant pairing:")
    device.start(in_use=False)  # the change opened it; use up that window
    await up()
    p = state()["ha"]["pairing"]
    c.check(p and p["open"] and 0 < p["seconds_left"] <= 6, f"open for a while after the password was set, also over the restart ({p})")
    keep = APIClient("127.0.0.1", API_PORT, None)
    stopped = asyncio.Event()

    async def on_stop(expected):
        stopped.set()

    await keep.connect(on_stop=on_stop, login=True)
    c.check(await ha() == "ok", "a client without a key gets in meanwhile")
    try:
        await asyncio.wait_for(stopped.wait(), 10)
    except asyncio.TimeoutError:
        pass
    c.check(stopped.is_set(), "closing ends connections without a key")
    await asyncio.sleep(1.2)  # the state's pairing info is refreshed once a second
    st = state()
    c.check(st["ha"]["pairing"] == {"open": False, "seconds_left": 0} and st["ha"]["paired"] is False,
            f"closed, and not shown as paired ({st['ha']})")
    c.check(await ha() != "ok" and await ha(zero_key) != "ok", "no connection without a key any more")
    device.start(in_use=False)
    await up()
    c.check(state()["ha"]["pairing"]["open"] is False and await ha() != "ok", "still closed after a restart")
    status, _, _ = http("POST", "/api/ha-pairing")
    await asyncio.sleep(1.3)
    c.check(status == 200 and state()["ha"]["pairing"]["open"] is True, "opened from the page")
    key = base64.b64encode(bytes(range(1, 33)))
    c.check(await ha(zero_key, set_key=key) == "ok", "Home Assistant connects and sets its key")
    await asyncio.sleep(1.5)
    st = state()
    c.check(st["ha"]["paired"] is True and st["ha"]["pairing"]["open"] is False, f"paired ({st['ha']})")
    c.check(await ha(key.decode()) == "ok", "connects with its key")
    c.check(await ha() != "ok" and await ha(zero_key) != "ok", "nobody else does")
    status, _, _ = http("POST", "/api/ha-pairing")
    c.check(status == 409, "opening the pairing again: 409, already paired")
    status, _, _ = http("POST", "/api/wifi?ap_password=third-psu-42")
    LOGIN["value"] = login("third-psu-42")
    device.start(in_use=False)
    await up()
    c.check(state()["ha"]["paired"] is True and await ha(key.decode()) == "ok", "a new password and a restart keep the pairing")
    c.check(await ha() != "ok", "...and don't let others in")

    print("Factory reset starts over:")
    status, _, _ = http("POST", "/api/factory-reset")
    c.check(status == 200, "factory reset accepted")
    await asyncio.sleep(1.5)
    device.start(in_use=False)
    LOGIN["value"] = None
    await up()
    st = state()
    c.check(st["access"] == {"managed": True, "password_missing": True, "login": False}, f"a new dongle again ({st['access']})")

    print("Update of a dongle that only has an own hotspot password:")
    device.stop()
    prefs.write_bytes(struct.pack("<IB", fnv1("riden_hotspot_v1"), 64) + b"old-hotspot-1".ljust(64, b"\0"))
    device.start(in_use=False)
    await up()
    st = state()
    c.check(st["access"] == {"managed": True, "password_missing": False, "login": False} and not st["setup_mode"],
            f"not locked, and no login by surprise ({st['access']})")
    c.check(st["hotspot"]["own_password"] is True, "its hotspot password is kept")
    c.check(await ha() == "ok", "Home Assistant connects as before")
    return c.failures


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only-updates", action="store_true", help="only the tests of the automatic update checks")
    ap.add_argument("--only-login", action="store_true", help="skip everything but the password and pairing tests")
    ap.add_argument("--workdir", required=True, type=Path)
    args = ap.parse_args()
    workdir = args.workdir.resolve()
    workdir.mkdir(parents=True, exist_ok=True)
    tty = workdir / "ttyRIDEN"
    sim_log = workdir / "sim.log"
    dev_log = workdir / "device.log"

    program = build(workdir, tty)

    sim = subprocess.Popen(
        [sys.executable, str(HERE / "rd6030_sim.py"), str(tty), "--start-unplugged"],
        stdout=open(sim_log, "w"),
        stderr=subprocess.STDOUT,
    )
    for _ in range(50):
        if tty.exists():
            break
        time.sleep(0.1)
    # Keep the host build's preferences (stored link settings) inside the work dir.
    # RIDEN_TEST_IN_USE: the first start is an update of a dongle that had WiFi, not a new one.
    env = dict(os.environ, ESPHOME_PREFDIR=str(workdir / "prefs"), RIDEN_TEST_IN_USE="1", RIDEN_TEST_PAIRING_S="6")
    if (workdir / "prefs").exists():
        shutil.rmtree(workdir / "prefs")
    log = open(dev_log, "w")
    procs = {}

    def start_device():
        procs["device"] = subprocess.Popen([str(program)], stdout=log, stderr=subprocess.STDOUT, env=env)

    def restart_device():
        procs["device"].terminate()
        procs["device"].wait()
        start_device()

    for f in ("latest-release", "latest-release.installed", "latest-release.checks"):
        (workdir / f).unlink(missing_ok=True)

    class Device:
        prefs_file = workdir / "prefs" / "riden-host-test.prefs"

        def stop(self):
            procs["device"].terminate()
            procs["device"].wait()

        def start(self, in_use, clear=False, checks=None):
            self.stop()
            if checks is not None:
                env["RIDEN_TEST_CHECKS"] = checks
            if clear:
                shutil.rmtree(workdir / "prefs", ignore_errors=True)  # not there yet right after the first start
            env.pop("RIDEN_TEST_IN_USE", None)
            if in_use:
                env["RIDEN_TEST_IN_USE"] = "1"
            start_device()

    start_device()
    try:
        failures = 0
        if args.only_updates:
            sim.send_signal(signal.SIGUSR1)  # plug the PSU in
            failures = run_update_tests(workdir, Device())
        elif args.only_login:
            sim.send_signal(signal.SIGUSR1)  # plug the PSU in
            time.sleep(1)
        else:
            failures = asyncio.run(run_tests(sim, sim_log, restart_device, program))
        if not args.only_updates:
            if not args.only_login:
                failures += run_update_tests(workdir, Device())
            failures += asyncio.run(run_login_tests(sim_log, Device()))
    finally:
        procs["device"].terminate()
        sim.terminate()
        procs["device"].wait()
        sim.wait()
        if tty.is_symlink():
            tty.unlink()
    print(f"\n{'ALL TESTS PASSED' if failures == 0 else f'{failures} FAILURE(S)'}")
    print(f"Logs: {dev_log} {sim_log}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())

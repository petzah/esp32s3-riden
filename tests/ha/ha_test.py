#!/usr/bin/env python3
"""End-to-end test with a real Home Assistant: sets it up, adds the simulated dongle through the
ESPHome integration's own dialog, then checks both directions (Home Assistant -> PSU, PSU and web
page -> Home Assistant). Runs inside the dongle container, see run.sh."""

import argparse
import json
import os
from pathlib import Path
import signal
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

HA = "http://homeassistant:8123"
DONGLE = "http://127.0.0.1:18080"
CLIENT_ID = HA + "/"
USER, PASSWORD = "test", "riden-test"
WORK = Path("/work")
UNKNOWN = ("unknown", "unavailable")


def request(url, body=None, token=None, form=False, method=None):
    """Returns (status, parsed JSON or text); status 0: no connection."""
    headers = {"Authorization": f"Bearer {token}"} if token else {}
    data = None
    if body is not None:
        data = urllib.parse.urlencode(body).encode() if form else json.dumps(body).encode()
        headers["Content-Type"] = "application/x-www-form-urlencoded" if form else "application/json"
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            status, raw = r.status, r.read().decode()
    except urllib.error.HTTPError as e:
        status, raw = e.code, e.read().decode()
    except OSError:
        return 0, None
    try:
        return status, json.loads(raw)
    except ValueError:
        return status, raw


def wait_until(what, probe, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = probe()
        if result:
            return result
        time.sleep(0.5)
    sys.exit(f"timed out: {what}")


def token_for(code):
    status, r = request(HA + "/auth/token", {"grant_type": "authorization_code", "code": code,
                                             "client_id": CLIENT_ID}, form=True)
    assert status == 200, (status, r)
    return r["access_token"]


def log_in():
    """Creates the test user in a new Home Assistant, else logs in. Returns an access token."""
    def first_start_steps():
        status, steps = request(HA + "/api/onboarding")
        if status == 200:
            return steps
        # Once all steps are done, a restarted Home Assistant has no such page any more.
        status, flow = request(HA + "/auth/login_flow", {
            "client_id": CLIENT_ID, "handler": ["homeassistant", None], "redirect_uri": CLIENT_ID})
        return [{"step": "user", "done": True}] if status == 200 and "flow_id" in flow else None

    steps = wait_until("Home Assistant's start", first_start_steps, 180)
    if not next(s["done"] for s in steps if s["step"] == "user"):
        status, r = request(HA + "/api/onboarding/users", {
            "client_id": CLIENT_ID, "name": "Test", "username": USER, "password": PASSWORD, "language": "en"})
        assert status == 200, (status, r)
        token = token_for(r["auth_code"])
    else:
        _, flow = request(HA + "/auth/login_flow", {
            "client_id": CLIENT_ID, "handler": ["homeassistant", None], "redirect_uri": CLIENT_ID})
        status, r = request(f"{HA}/auth/login_flow/{flow['flow_id']}", {
            "client_id": CLIENT_ID, "username": USER, "password": PASSWORD})
        assert r.get("type") == "create_entry", r
        token = token_for(r["result"])
    for step in steps:  # the remaining pages of the first start, so the web page opens right away
        if not step["done"] and step["step"] != "user":
            body = {"client_id": CLIENT_ID, "redirect_uri": CLIENT_ID} if step["step"] == "integration" else {}
            request(f"{HA}/api/onboarding/{step['step']}", body, token)
    return token


def add_dongle(token):
    """Adds the dongle through the ESPHome integration's dialog, unless it is there already."""
    _, entries = request(HA + "/api/config/config_entries/entry?domain=esphome", token=token)
    if entries:
        return False
    flows = HA + "/api/config/config_entries/flow"
    status, r = request(flows, {"handler": "esphome", "show_advanced_options": False}, token)
    assert status == 200 and r["type"] == "form", (status, r)
    status, r = request(f"{flows}/{r['flow_id']}", {"host": "dongle", "port": 16053}, token)
    while status == 200 and r["type"] == "form" and not r["errors"]:  # "Do you want to add ...?"
        status, r = request(f"{flows}/{r['flow_id']}", {}, token)
    assert r["type"] == "create_entry", r
    return True


class Test:
    def __init__(self, token):
        self.token, self.failures, self.ids = token, 0, {}

    def check(self, ok, what):
        print(f"  [{'PASS' if ok else 'FAIL'}] {what}", flush=True)
        self.failures += not ok

    def find_entities(self):
        """Entity ids by the names in host-test.yaml."""
        _, states = request(HA + "/api/states", token=self.token)
        _, reg = request(HA + "/api/template", {"template":
                         "{{ integration_entities('esphome') | to_json }}"}, self.token)
        mine = {s["entity_id"]: s["attributes"].get("friendly_name", "") for s in states if s["entity_id"] in reg}
        prefix = os.path.commonprefix(list(mine.values()))
        self.ids = {name[len(prefix):]: e for e, name in mine.items()}
        return self.ids

    def ha(self, name):
        _, s = request(f"{HA}/api/states/{self.ids[name]}", token=self.token)
        return s

    def value(self, name):
        s = self.ha(name)["state"]
        try:
            return float(s)
        except ValueError:
            return s

    def expect(self, name, want, what, timeout=10):
        deadline = time.monotonic() + timeout
        while True:
            v = self.value(name)
            ok = want(v) if callable(want) else (abs(v - want) < 0.006 if isinstance(v, float) and
                                                 isinstance(want, (int, float)) else v == want)
            if ok or time.monotonic() > deadline:
                break
            time.sleep(0.2)
        self.check(ok, f"{what} (got {v!r})")

    def call(self, service, name, **data):
        domain, action = service.split(".")
        status, r = request(f"{HA}/api/services/{domain}/{action}", {"entity_id": self.ids[name], **data}, self.token)
        return status

    def dongle(self):
        return request(DONGLE + "/api/state")[1]

    def psu(self, probe, what, timeout=8):
        """Waits until probe(the dongle's state) is true."""
        deadline = time.monotonic() + timeout
        while not (ok := probe(self.dongle())) and time.monotonic() < deadline:
            time.sleep(0.2)
        self.check(ok, what)

    def web(self, query):
        return request(f"{DONGLE}/api/set?{query}", {}, method="POST")[0]


def signal_sim(sig):
    os.kill(int((WORK / "sim.pid").read_text()), sig)


def run(t):
    print("The dongle in Home Assistant:")
    expected = ["Output Voltage", "Output Current", "Output Power", "Input Voltage", "Energy", "Charge",
                "PSU Connected", "OVP Tripped", "Status", "Model", "Voltage Setpoint", "Current Setpoint", "OVP Limit",
                "OCP Limit", "Backlight", "Output", "Remote Control", "Preset", "HA Reporting", "Released Check",
                "Sync Clock", "Firmware", "Dongle Board", "Dongle Chip", "Dongle Flash"]
    missing = [n for n in expected if n not in t.ids]
    t.check(not missing, f"{len(t.ids)} entities, none missing {missing or ''}")
    t.expect("Dongle Board", "Test Board", "Dongle Board")
    units = {n: t.ha(n)["attributes"].get("unit_of_measurement") for n in
             ("Output Voltage", "Output Current", "Output Power", "Energy", "Voltage Setpoint")}
    t.check(list(units.values()) == ["V", "A", "W", "Wh", "V"], f"units {units}")
    t.check(t.ha("Energy")["attributes"].get("device_class") == "energy" and
            t.ha("Energy")["attributes"].get("state_class", "").startswith("total"), "Energy fits the energy dashboard")

    print("Remote control:")
    t.call("switch.turn_off", "Remote Control")
    t.expect("Status", "Front panel", "released: status 'Front panel'")
    t.expect("Output Voltage", lambda v: v in UNKNOWN, "released: no reading")
    t.call("switch.turn_on", "Remote Control")
    t.expect("PSU Connected", "on", "taken over: PSU connected", 15)
    t.expect("Model", "RD6030", "model")
    t.expect("Input Voltage", 62.5, "input voltage")

    print("Home Assistant sets, the PSU follows:")
    t.call("number.set_value", "Voltage Setpoint", value=7.5)
    t.call("number.set_value", "Current Setpoint", value=2)
    t.psu(lambda s: s["output"]["v_set"] == 7.5 and s["output"]["i_set"] == 2, "7.50 V / 2.00 A on the PSU")
    t.expect("Voltage Setpoint", 7.5, "Voltage Setpoint reads back")
    t.call("switch.turn_on", "Output")
    t.expect("Output Voltage", 7.5, "output on: 7.50 V")
    t.expect("Output Current", 0.75, "output on: 0.75 A into 10 ohm")
    t.check(t.call("number.set_value", "Voltage Setpoint", value=500) >= 400, "500 V refused by Home Assistant")
    t.call("number.set_value", "Backlight", value=2)
    t.psu(lambda s: s["settings"]["backlight"] == 2, "backlight 2")
    t.call("switch.turn_off", "Buzzer")
    t.psu(lambda s: s["settings"]["buzzer"] is False, "buzzer off")
    t.check(t.call("button.press", "Sync Clock") == 200, "Sync Clock pressed")
    deadline = time.monotonic() + 5
    while not (ok := "write regs 48..53" in (WORK / "sim.log").read_text()) and time.monotonic() < deadline:
        time.sleep(0.2)
    t.check(ok, "PSU clock written")

    print("The web page sets, Home Assistant follows:")
    t.web("voltage=6&ovp=20")
    t.expect("Voltage Setpoint", 6, "Voltage Setpoint 6.00 V")
    t.expect("OVP Limit", 20, "OVP Limit 20.00 V")
    t.web("output=0")
    t.expect("Output", "off", "output off")

    print("Presets:")
    options = t.ha("Preset")["attributes"]["options"]
    t.check(options == [f"M{n}" for n in range(10)], f"options {options}")
    t.expect("Preset", "M0", "M0 shown")
    t.call("select.select_option", "Preset", option="M1")
    t.psu(lambda s: s["output"]["preset"] == 1 and s["output"]["v_set"] == 5, "M1 recalled: 5.00 V on the PSU")
    t.expect("Preset", "M1", "M1 shown")
    t.call("switch.turn_on", "Output")
    t.expect("Output", "on", "output on")
    t.call("select.select_option", "Preset", option="M0")
    t.psu(lambda s: s["output"]["preset"] == 0 and s["output"]["v_set"] == 12 and s["output"]["i_set"] == 5,
          "M0 recalled: its own 12.00 V / 5.00 A on the PSU")
    t.expect("Preset", "M0", "M0 shown")
    t.expect("Output", "off", "output off after the recall")
    t.web("recall=6")
    t.expect("Preset", "M6", "M6 recalled on the web page: shown")
    signal_sim(signal.SIGHUP)
    t.expect("Preset", "M0", "PSU turned off and on: back to M0")
    t.expect("Voltage Setpoint", 12, "...with M0's voltage")

    print("Protection:")
    t.call("number.set_value", "OVP Limit", value=30)
    t.call("switch.turn_on", "Output")
    t.expect("Output Voltage", 12, "output on: 12.00 V")
    t.call("number.set_value", "OVP Limit", value=8)
    t.expect("OVP Tripped", "on", "OVP Tripped")
    t.expect("Output", "off", "output switched off")
    t.call("number.set_value", "OVP Limit", value=62)
    t.expect("OVP Tripped", "off", "OVP cleared")

    print("Reporting and checks:")
    t.call("select.select_option", "HA Reporting", option="10s")
    t.psu(lambda s: s["link"]["ha_report_s"] == 10, "HA Reporting 10s")
    t.call("select.select_option", "HA Reporting", option="1s")
    t.expect("HA Reporting", "1s", "HA Reporting back to 1s")

    print("Firmware update:")
    installed = t.ha("Firmware")
    t.check(installed["state"] == "off" and installed["attributes"]["installed_version"] == "0.0.0-test",
            f"no check yet: installed version shown ({installed['attributes']['installed_version']}), nothing offered")
    t.expect("Update Check", "unknown", "no check yet: Update Check unknown")
    (WORK / "latest-release").write_text("ERROR\n")
    request(DONGLE + "/api/firmware?check=1", {}, method="POST")
    t.expect("Update Check", "on", "release server unreachable: Update Check shows a problem")
    t.check(t.ha("Firmware")["state"] == "off", "...and no update is offered")
    (WORK / "latest-release").write_text("9.9.9\n")
    t.check(request(DONGLE + "/api/firmware?check=1", {}, method="POST")[0] == 200, "check for updates accepted")
    t.expect("Firmware", "on", "update 9.9.9 offered")
    t.expect("Update Check", "off", "Update Check OK")
    t.check(t.ha("Firmware")["attributes"]["latest_version"] == "9.9.9", "version shown")
    t.call("update.install", "Firmware")
    deadline = time.monotonic() + 8
    while not (ok := (WORK / "latest-release.installed").exists()) and time.monotonic() < deadline:
        time.sleep(0.2)
    t.check(ok, "installed from Home Assistant")

    print("Connections lost and back:")
    signal_sim(signal.SIGUSR1)
    t.expect("PSU Connected", "off", "PSU unplugged", 20)
    signal_sim(signal.SIGUSR1)
    t.expect("PSU Connected", "on", "PSU plugged in again", 20)
    os.kill(int((WORK / "device.pid").read_text()), signal.SIGTERM)
    t.expect("Remote Control", "unavailable", "dongle restarts: unavailable")
    t.expect("Remote Control", lambda v: v in ("on", "off"), "dongle back in Home Assistant", 60)
    t.expect("Preset", lambda v: v == "M0" or t.value("Remote Control") == "off", "state restored")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--setup-only", action="store_true")
    args = ap.parse_args()
    started = time.monotonic()
    wait_until("the dongle's build and start", lambda: request(DONGLE + "/api/state")[0] == 200, 400)
    token = log_in()
    print("dongle added to Home Assistant" if add_dongle(token) else "dongle already in Home Assistant", flush=True)
    t = Test(token)
    wait_until("the dongle's entities", lambda: "Preset" in t.find_entities() and
               t.value("Remote Control") in ("on", "off"), 60)
    print(f"ready after {time.monotonic() - started:.0f} s")
    if args.setup_only:
        return 0
    run(t)
    print(f"\n{'ALL TESTS PASSED' if not t.failures else f'{t.failures} FAILURE(S)'} ({time.monotonic() - started:.0f} s)")
    return 1 if t.failures else 0


if __name__ == "__main__":
    sys.exit(main())

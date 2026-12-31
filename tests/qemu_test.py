"""Runs in the image of tests/qemu.sh: boots the firmware in QEMU and checks HTTPS from outside.

qemu_test.py <directory with factory.bin, ota.bin, vendor.key, vendor.pem> <seconds of load>
"""

import base64
import concurrent.futures
import hashlib
import http.client
import http.server
import json
from pathlib import Path
import re
import socket
import ssl
import subprocess
import sys
import threading
import time
import urllib.parse

OUT = Path(sys.argv[1])
LOAD_S = float(sys.argv[2]) / 2  # in each of two rounds
QEMU = "/opt/qemu/bin/qemu-system-xtensa"
HTTP, HTTPS = 8080, 8443
NAME = "riden-a1b2c3"
PASSWORD = "bench-psu-42"
LOG = OUT / "device.log"
failures = 0


def check(ok, what):
    global failures
    print(f"  [{'PASS' if ok else 'FAIL'}] {what}", flush=True)
    failures += not ok


def log():
    return LOG.read_text(errors="replace") if LOG.exists() else ""


def wait_log(text, count, timeout):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if log().count(text) >= count:
            return True
        time.sleep(0.2)
    return False


class Named(http.client.HTTPSConnection):
    """Connects to the forwarded port, and verifies the certificate for another name."""

    def __init__(self, name, context):
        super().__init__("127.0.0.1", HTTPS, timeout=20, context=context)
        self.name = name

    def connect(self):
        self.sock = self._context.wrap_socket(socket.create_connection(("127.0.0.1", HTTPS), 20), server_hostname=self.name)


INSECURE = ssl._create_unverified_context()


def request(method, path, body=None, headers=None, tls=INSECURE, login=True, name=NAME + ".local", connection=None):
    conn = connection or (Named(name, tls) if tls else http.client.HTTPConnection("127.0.0.1", HTTP, timeout=20))
    h = {"Host": name, **(headers or {})}
    if login:
        h["Authorization"] = "Basic " + base64.b64encode(f"admin:{PASSWORD}".encode()).decode()
    conn.request(method, path, body, h)
    r = conn.getresponse()
    data = r.read()
    if connection is None:
        conn.close()
    return r.status, r.headers, data


def state(tls=INSECURE):
    return json.loads(request("GET", "/api/state", tls=tls)[2])["dongle"]


def http_answers():
    try:
        return request("GET", "/", tls=None)[0] == 200
    except (OSError, http.client.HTTPException):
        return False


class Updates(http.server.BaseHTTPRequestHandler):
    """The update server and GitHub, for the dongle."""

    asked = []  # paths with their parameters
    version = "0.0.0-test"
    broken = False  # downloads fail

    def do_GET(self):
        self.asked.append(self.path)
        path = self.path.split("?")[0]
        image = (OUT / "ota.bin").read_bytes()
        if path in ("/v1/manifest", "/github/manifest.json"):
            place = "v1" if path.startswith("/v1") else "github"
            ota = {"path": f"http://10.0.2.2:8090/{place}/firmware/x.ota.bin?from=0.0.0-test", "md5": hashlib.md5(image).hexdigest()}
            body = json.dumps({"name": "Test", "version": self.version, "builds": [{"chipFamily": "ESP32", "ota": ota}]}).encode()
        elif not self.broken:
            body = image
        else:
            return self.send_error(502)
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


def wait_asked(count, timeout):
    """The requests so far, once there are `count` (or the time is up)."""
    end = time.monotonic() + timeout
    while len(Updates.asked) < count and time.monotonic() < end:
        time.sleep(0.1)
    return Updates.asked[:]


def parameters(path):
    return dict(urllib.parse.parse_qsl(urllib.parse.urlsplit(path).query))


def post(path):
    return request("POST", path, headers={"Content-Length": "0"})[0]


def wait_firmware(state_name, timeout):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if json.loads(request("GET", "/api/state")[2])["firmware"]["state"] == state_name:
            return True
        time.sleep(0.5)
    return False


def updates(starts):
    """`starts`: how often the dongle has started so far."""
    post("/api/set?auto_check=0")
    time.sleep(1)
    post("/api/reboot")
    n = len(Updates.asked)
    wait_log("Listening on port 443", starts + 1, 200)
    time.sleep(16)
    check(len(Updates.asked) == n, "automatic checks off: none after a restart")
    check(post("/api/firmware?check=1") == 200 and wait_asked(n + 1, 15)[n:] == ["/github/manifest.json"], "Check now asks GitHub directly")
    check(post("/api/set?auto_check=1") == 200, "automatic checks on")
    asked = wait_asked(n + 2, 30)
    p = parameters(asked[-1])
    check(asked[-1].startswith("/v1/manifest?") and p.get("why") == "start" and p.get("reset") == "normal", f"the dongle asks the update server: {p}")
    check(p.get("mem") in ("ok", "low") and set(p) == {"from", "board", "model", "psu", "why", "mem", "reset"}, "nothing else is sent")

    Updates.version, Updates.broken = "9.9.9", True
    n = len(Updates.asked)
    check(post("/api/firmware?check=1") == 200 and wait_firmware("available", 20), "a new release is offered")
    check(post("/api/firmware?install=1") == 200, "install it, but the update server doesn't have the file")
    asked = wait_asked(n + 3, 30)[n:]
    check(len(asked) == 3 and "reset" not in parameters(asked[0]) and asked[1].startswith("/v1/firmware/") and asked[2] == "/github/manifest.json",
          f"the dongle turns to GitHub ({asked})")
    wait_firmware("available", 20)
    time.sleep(2)
    n = len(Updates.asked)
    post("/api/firmware?check=1")
    check(parameters(wait_asked(n + 1, 15)[-1]).get("update") == "failed", "the update server hears that it failed")
    time.sleep(2)
    post("/api/firmware?check=1")
    check("update" not in parameters(wait_asked(n + 2, 15)[-1]), "but only once")
    Updates.broken = False
    time.sleep(2)
    n = len(Updates.asked)
    check(post("/api/firmware?install=1") == 200 and wait_log("Listening on port 443", starts + 2, 200), "installed from the update server, restarted")
    # The image is the same as before, not 9.9.9: as after a new version that didn't start.
    p = parameters(wait_asked(n + 2, 60)[-1])
    check(p.get("why") == "start" and p.get("update") == "failed" and p.get("reset") == "normal", f"the old version still runs, which it says: {p}")


def main():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 8090), Updates)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    flash = OUT / "flash.bin"
    image = (OUT / "factory.bin").read_bytes()
    flash.write_bytes(image + b"\xff" * (4 * 1024 * 1024 - len(image)))
    LOG.unlink(missing_ok=True)
    qemu = subprocess.Popen(
        [QEMU, "-nographic", "-machine", "esp32", "-m", "4M", "-drive", f"file={flash},if=mtd,format=raw",
         "-nic", f"user,model=open_eth,hostfwd=tcp:127.0.0.1:{HTTP}-:80,hostfwd=tcp:127.0.0.1:{HTTPS}-:443",
         "-global", "driver=timer.esp32.timg,property=wdt_disable,value=true"],
        stdin=subprocess.DEVNULL, stdout=open(LOG, "wb"), stderr=subprocess.STDOUT)
    try:
        run()
    finally:
        qemu.kill()
    text = log()
    crashes = re.findall(r"Guru Meditation.*|abort\(\) was called.*|.*stack overflow.*|.*task_wdt.*", text)
    check(not crashes, f"no crash {crashes[:3]}")
    print("Highest stack use, from the log:", re.findall(r"stack left: (\d+)", text))
    print(f"\n{failures} FAILED, log: {LOG}" if failures else "\nALL QEMU TESTS PASSED")
    return failures != 0


def run():
    start = time.monotonic()
    if not wait_log("Listening on port 443", 1, 200):
        check(False, "HTTPS starts")
        print(log()[-3000:])
        return
    check(True, f"HTTPS starts by itself, {time.monotonic() - start:.1f} s after power on")
    status, _, page = request("GET", "/", login=False)
    check(status == 200 and page[:2] == b"\x1f\x8b", f"the page over HTTPS ({len(page)} bytes)")
    check(http_answers(), "HTTP answers too")
    check(request("GET", "/api/v1/certificate", login=False)[0] == 403, "new dongle: the API is locked over HTTPS too")
    request("POST", f"/api/wifi?ap_password={PASSWORD}", login=False, headers={"Content-Length": "0"})
    time.sleep(1)
    request("POST", "/api/reboot", login=False, headers={"Content-Length": "0"})  # with WiFi it restarts by itself
    check(wait_log("Listening on port 443", 2, 200), "password set over HTTPS, the dongle restarted")

    check(request("GET", "/api/state", login=False)[0] == 401, "401 without the password")
    status, headers, ca = request("GET", "/api/v1/certificate")
    check(status == 200 and headers["Content-Type"] == "application/x-x509-ca-cert" and
          headers["Content-Disposition"] == f'attachment; filename="{NAME}.crt"', "authority's certificate downloads as a file")
    d = state()["https"]
    digest = hashlib.sha256(ssl.PEM_cert_to_DER_cert(ca.decode())).hexdigest().upper()
    check(d["ca_sha256"] == ":".join(re.findall("..", digest)), "fingerprint in the state")
    check(d["running"] and d["http_enabled"] and not d["endorsed"], f"state: {d}")
    trust = ssl.create_default_context(cadata=ca.decode())
    check(request("GET", "/api/state", tls=trust)[0] == 200, f"verified as {NAME}.local with that authority")
    check(request("GET", "/api/state", tls=trust, name="10.0.2.15")[0] == 200, "verified by its IP address")
    for context, name, what in ((trust, "riden-ffffff.local", "for another name"),
                                (ssl.create_default_context(), NAME + ".local", "without that authority")):
        try:
            request("GET", "/api/state", tls=context, name=name)
            check(False, f"refused {what}")
        except ssl.SSLCertVerificationError as e:
            check(True, f"refused {what}: {e.verify_message}")
    check(request("POST", "/api/v1/output", "{}", {"Origin": "https://evil.example", "Content-Type": "application/json"})[0] == 403,
          "cross-site POST refused")
    check(request("POST", "/api/v1/output", "x" * 9000, {"Content-Type": "application/json"})[0] == 413, "9000 byte body: 413")
    conn = Named(NAME + ".local", trust)
    times = []
    for _ in range(20):
        t = time.monotonic()
        assert request("GET", "/api/state", connection=conn)[0] == 200
        times.append(time.monotonic() - t)
    conn.close()
    check(True, f"20 requests on one connection: first {times[0] * 1000:.0f} ms, then {sorted(times[1:])[9] * 1000:.0f} ms")

    memory = [state()["memory"]]
    for _ in range(2):
        results = load(trust)
        check(results["bad"] == 0 and results["https"] > 0 and results["http"] > 0, f"load, 2 HTTPS and 3 HTTP clients: {results}")
        for _ in range(5):
            assert request("GET", "/api/state", tls=trust)[0] == 200  # a new connection each time
        time.sleep(6)  # closed connections take memory for a while
        memory.append(state()["memory"])
    for m in memory:
        print("        memory:", m)
    # The first round may leave something behind once, but it must not grow.
    check(memory[1]["free"] - memory[2]["free"] < 3000, "no memory lost")
    check(memory[2]["min_free"] > 30000, "memory left at the worst moment")

    r = subprocess.run([sys.executable, "-B", "/src/tools/dongle_ca.py", "--key", OUT / "vendor.key", "--cert", OUT / "vendor.pem",
                        "endorse", f"127.0.0.1:{HTTPS}"], env={"RIDEN_PASSWORD": PASSWORD, "HOME": "/tmp"}, capture_output=True, text=True)
    check(r.returncode == 0, f"dongle_ca.py endorse: {(r.stdout + r.stderr).strip()}")
    wait_log("Listening on port 443", 3, 20)
    vendor = ssl.create_default_context(cadata=(OUT / "vendor.pem").read_text())
    check(request("GET", "/api/state", tls=vendor)[0] == 200, "verified with only the vendor's authority")
    check(request("GET", "/api/state", tls=trust)[0] == 200, "still verified with the dongle's own authority")
    check(request("POST", "/api/v1/certificate", ca, {"Content-Type": "application/x-pem-file"})[0] == 400, "a self-signed one isn't an endorsement")

    check(request("POST", "/api/set?http=0", tls=None, headers={"Content-Length": "0"})[0] == 409, "HTTP can't be turned off over HTTP")
    check(request("POST", "/api/set?http=0", headers={"Content-Length": "0"})[0] == 200, "HTTP off, asked over HTTPS")
    time.sleep(3)
    check(not http_answers(), "HTTP is closed")
    check(not state()["https"]["http_enabled"], "HTTPS still answers")
    request("POST", "/api/reboot", headers={"Content-Length": "0"})
    check(wait_log("Listening on port 443", 4, 200), "restarted")
    time.sleep(3)
    d2 = state(tls=vendor)["https"]
    check(d2["endorsed"] and d2["ca_sha256"] == d["ca_sha256"] and not d2["http_enabled"], "same authority, endorsement and HTTP off after a restart")
    check(not http_answers(), "HTTP stays closed")
    check(request("POST", "/api/set?http=1", headers={"Content-Length": "0"})[0] == 200, "HTTP on again")
    time.sleep(3)
    check(http_answers(), "HTTP answers again")
    updates(4)
    check(log().count("Making a certificate") == 1, "one certificate in all this time")


def load(trust):
    end = time.monotonic() + LOAD_S
    out = {"https": 0, "http": 0, "bad": 0, "reconnects": 0}

    def client(tls):
        conn = None
        while time.monotonic() < end:
            fresh = conn is None
            conn = conn or (Named(NAME + ".local", trust) if tls else http.client.HTTPConnection("127.0.0.1", HTTP, timeout=20))
            try:
                ok = request("GET", "/api/state", connection=conn)[0] == 200
                out["https" if tls else "http"] += ok
                out["bad"] += not ok
            except (OSError, http.client.HTTPException) as e:
                conn.close()
                conn = None
                out["bad" if fresh else "reconnects"] += 1
                if fresh:
                    print("       ", repr(e))
            time.sleep(0.2)

    with concurrent.futures.ThreadPoolExecutor() as pool:
        list(pool.map(client, [True, True, False, False, False]))
    return out


if __name__ == "__main__":
    sys.exit(main())

"""Runs in the image of tests/qemu.sh: boots the firmware in QEMU and checks HTTPS from outside.

qemu_test.py <directory with factory.bin, vendor.key, vendor.pem> <seconds of load>
"""

import base64
import concurrent.futures
import hashlib
import http.client
import json
from pathlib import Path
import re
import socket
import ssl
import subprocess
import sys
import time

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


def main():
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

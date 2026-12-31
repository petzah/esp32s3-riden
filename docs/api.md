# Integrations: REST API and MCP

[README](../README.md) · [Hardware](hardware.md) · [Setup](setup.md) · [Updates](updates.md) · [Using it](usage.md) · [Configuration](configuration.md) · [REST API and MCP](api.md) · [Development](development.md)

Besides the web page and Home Assistant, the dongle has two interfaces for other
software, a REST API and an MCP server:

| Interface | URL | For |
|---|---|---|
| **REST API v1** | `http://riden-xxxxxx.local/api/v1/` | scripts, test benches, Node-RED, Home Assistant `rest_command`, anything that speaks HTTP and JSON |
| **MCP server** | `http://riden-xxxxxx.local/mcp` | AI assistants (Claude Code, Claude Desktop, other MCP clients) |

Home Assistant uses neither: it has its own connection on port 6053 (see [Using the dongle](usage.md#entities)).

Both run on the dongle itself: no extra server, no cloud. Both are also at `/psu/api/v1/` and
`/psu/mcp`. In setup mode (the dongle's hotspot with the public password `ridenpsu`, see
[Hotspot](setup.md#hotspot), or a new dongle without a password) both answer 403.

**AI agents:** give one the dongle's address (`http://riden-xxxxxx.local/`). The page points it to
`/llms.txt` ([llmstxt.org](https://llmstxt.org)), which explains the MCP server, the REST API and
the safety rules. It follows the [MCP settings](#settings): with `read_only` or limits set, it tells agents
to keep to them with the REST API too. That is an instruction, not a lock: only the MCP server
enforces them.

The web page's own API (`/api/state`, `/api/set`, …) belongs to the page and may change with it.
Integrations should use v1. Its names and units stay the same within version 1.

## Security

- **Login:** every page and both interfaces need HTTP Basic auth with the user name `admin` and the
  dongle's [password](setup.md#password) (`curl -u admin:secret …`, `Authorization: Basic …`); without
  it they answer 401. A dongle updated from version 2.5.3 or older has no login until you set a password:
  until then **anyone on your network can control the PSU**. The examples below leave the login out.
- **HTTPS:** all of this also works at `https://riden-xxxxxx.local/`. The dongle makes its own certificate:
  download its authority once and check it ([HTTPS](setup.md#https)), then for example
  `curl --cacert riden-xxxxxx.crt -u admin:secret https://riden-xxxxxx.local/api/v1/status`. If HTTP was turned off on the page, only HTTPS works.
- **Browsers:** a web page from another site can't use the API or MCP. ESPHome refuses
  cross-site requests. The dongle also refuses browser requests that don't address it by its own
  name (`riden-xxxxxx`, `riden-xxxxxx.local`) or IP address. That blocks DNS rebinding. Clients
  that aren't browsers (curl, scripts, MCP clients) send no `Origin` header and aren't affected.
- **Remote access:** don't forward the dongle's port to the internet. Basic auth and a small
  web server aren't meant for that. Reach your network over a VPN (WireGuard, Tailscale, …), or go through
  Home Assistant.
- **AI assistants:** the MCP server can be read-only, or capped below the PSU's rating. See
  [MCP settings](#settings).

## REST API v1

All responses are JSON. Values are in SI units (V, A, W, Ah, Wh, °C). A value that hasn't been
read from the PSU yet is `null`.

| Method | Path | Body | What |
|---|---|---|---|
| GET | `api/v1/` | | API version and endpoint list |
| GET | `api/v1/status` | | measurements and output state |
| GET | `api/v1/info` | | model, firmware, serial, accepted ranges, dongle, MCP settings |
| GET | `api/v1/presets` | | presets M1–M9, then M0 (the manual setting) as `slot` 0 |
| GET | `api/v1/settings` | | PSU menu settings |
| GET | `api/v1/history` | | RAM history, paged: `?after=<seq>&limit=<n>`; `aggregate=1`: 5 min averages with lowest and highest, last 24 h |
| GET | `api/v1/certificate` | | the dongle's certificate authority for [HTTPS](setup.md#https), as a PEM file |
| POST | `api/v1/certificate` | the endorsed certificate (PEM) | for the maker of a dongle: stores that authority, signed by the vendor ([Development](development.md#https-certificates)). Nothing else is accepted |
| POST | `api/v1/output` | `voltage`, `current`, `ovp`, `ocp`, `enabled` (any) | setpoints, protection limits, output on/off |
| POST | `api/v1/settings` | `buzzer`, `backlight` (0–5), `language` (0–15), `boot_logo`, `output_on_power_up`, `confirm_preset_recall`, `keep_output_on_recall` (any) | PSU menu settings |
| POST | `api/v1/presets/<n>` | `voltage`, `current`, `ovp`, `ocp` (all) | store preset n (1–9) |
| POST | `api/v1/presets/<n>/recall` | | make preset n active (0–9; 0 = back to the manual setting) |
| POST | `api/v1/remote` | `enabled` | `false` releases the PSU keypad (the dongle stops polling), `true` takes over again |
| POST | `api/v1/clock/sync` | | set the PSU clock from the dongle's time |

**POST bodies** are a JSON object (`Content-Type: application/json`). Form or query parameters
with the same names also work (`curl -d voltage=5`; booleans as `true`/`false` or `1`/`0`). In a
JSON body, an unknown field is an error, so a typo doesn't get ignored.

**Writes are queued.** The dongle applies them on its next poll of the PSU (every 250 ms by
default) and answers at once with `202 {"ok":true}`. Read `status` afterwards to see the
result. One request applies its fields in a fixed order: setpoints and limits first, then
`enabled`. So `{"voltage":5,"current":0.5,"enabled":true}` never switches on at the old voltage.

**Errors** come back as `{"ok":false,"error":"…"}`:

| Status | Meaning |
|---|---|
| 400 | invalid request: unknown field, wrong type, value out of range (the message says which) |
| 401 | login missing or wrong (sent by the web server, without a JSON body) |
| 403 | refused browser request (see [Security](#security)), or setup mode (see [Hotspot](setup.md#hotspot)) |
| 404 | no such endpoint or preset slot |
| 405 | wrong method (the `Allow` header names the right one) |
| 409 | the PSU can't be reached now: not connected, or remote control is off (`POST api/v1/remote {"enabled":true}`) |
| 413 | body over 8 KB |
| 503 | `certificate` only: it is still being made, a few seconds after the first start |

**Accepted ranges** come from the model: setpoints up to 2 % over the rating, OVP/OCP up to
10 % over, in the model's resolution. `GET api/v1/info` reports them under `limits`. The PSU
enforces its own limits on top.

### Status

`GET api/v1/status`:

```json
{
  "connected": true,
  "remote_control": true,
  "model": "RD6030",
  "output": {"enabled": true, "mode": "CV", "voltage": 11.99, "current": 1.20, "power": 14.39},
  "setpoint": {"voltage": 12.00, "current": 1.50},
  "protection": {"ovp": 62.00, "ocp": 31.00, "tripped": null},
  "input_voltage": 48.10,
  "temperature": {"internal": 31, "probe": null},
  "energy": {"charge_ah": 0.123, "energy_wh": 1.480},
  "battery": {"mode": false, "voltage": 0.00},
  "preset": 0,
  "keypad_locked": true
}
```

- `connected`: the PSU answers. While it's `false`, the PSU's values are `null`.
- `remote_control`: `false` while the keypad is released for front-panel use. The dongle then
  doesn't talk to the PSU, so the values are the last ones read. This is what happens after boot by default (`remote_control_on_boot`).
- `output.mode`: `OFF`, `CV`, `CC`, or `OVP`/`OCP` when a protection tripped (the output is then off).
- `protection.ovp`/`ocp`: the limits in force, which are the recalled preset's own if one is active.
- `preset`: the active preset, 0 = M0. The PSU doesn't report one recalled on its keypad, so when the dongle
  takes over it compares the live voltage and current with the stored presets. `null` while the keypad is
  released, and if several presets match.
- `keypad_locked`: the PSU locks its keypad while the dongle talks to it, so this is `true` with remote control on.
- `temperature.probe`: `null` without the external probe.

### Examples

```sh
D=http://riden-xxxxxx.local
curl $D/api/v1/status
curl -X POST $D/api/v1/remote  -H 'Content-Type: application/json' -d '{"enabled":true}'
curl -X POST $D/api/v1/output  -H 'Content-Type: application/json' -d '{"voltage":5,"current":0.5,"enabled":true}'
curl -X POST $D/api/v1/output  -d enabled=false
curl -X POST $D/api/v1/presets/3 -H 'Content-Type: application/json' -d '{"voltage":3.3,"current":0.2,"ovp":4,"ocp":0.3}'
curl -X POST $D/api/v1/presets/3/recall
```

Python, standard library only:

```python
import json, time, urllib.request

D = "http://riden-xxxxxx.local/api/v1/"

def get(path):
    return json.load(urllib.request.urlopen(D + path))

def post(path, **fields):
    req = urllib.request.Request(D + path, json.dumps(fields).encode(), {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req))

post("remote", enabled=True)
post("output", voltage=3.3, current=0.1, enabled=True)
time.sleep(1)
print(get("status")["output"])          # {'enabled': True, 'mode': 'CV', 'voltage': 3.3, ...}
post("output", enabled=False)
```

Home Assistant without the ESPHome integration, e.g. a script button:

```yaml
rest_command:
  psu_output:
    url: http://riden-xxxxxx.local/api/v1/output
    method: POST
    content_type: application/json
    payload: '{"enabled": {{ enabled | to_json }}}'
```

The full schema is in [openapi.yaml](openapi.yaml). It loads in Swagger UI, Postman or any
code generator.

## MCP server

The MCP server lets an AI assistant read and control the PSU: "set 5 V with a 200 mA limit and
switch on", "what's the load drawing?", "plot the last 10 minutes".

It speaks MCP over Streamable HTTP. Each request gets one JSON response; there are no SSE
streams and no sessions. It accepts protocol version **2026-07-28** (stateless) and the earlier
**2025-11-25**, **2025-06-18** and **2025-03-26** (with `initialize`). So current and older
clients both work.

### Connecting

**Claude Code** (and other clients that take an HTTP MCP URL):

```sh
claude mcp add --transport http riden http://riden-xxxxxx.local/mcp \
  --header "Authorization: Basic $(printf 'admin:secret' | base64 -w0)"
```

**Clients that only start local (stdio) servers**, such as Claude Desktop's config file: use the
bridge in `tools/riden_mcp_bridge.py`. It's one file with no dependencies beyond Python 3.8:

```json
{
  "mcpServers": {
    "riden": {
      "command": "python3",
      "args": ["/path/to/riden_mcp_bridge.py", "http://riden-xxxxxx.local/mcp"],
      "env": {"RIDEN_USER": "admin", "RIDEN_PASSWORD": "secret"}
    }
  }
}
```

Leave out `env` if there's no login. If `.local` names don't resolve on your computer, use the
dongle's IP address.

### Tools

| Tool | Arguments | What it does |
|---|---|---|
| `get_status` | | everything in `status` above, plus the accepted ranges (`limits`, MCP caps included) and the poll interval |
| `set_output` | `voltage`, `current`, `enabled` (any) | setpoints and output on/off (setpoints first) |
| `set_protection` | `ovp`, `ocp` (any) | protection thresholds |
| `list_presets` | | presets M1–M9, M0 (slot 0, the manual setting) and the active one |
| `save_preset` | `slot`, `voltage`, `current`, `ovp`, `ocp` | store a preset |
| `recall_preset` | `slot` | make a preset active (its values take effect at once) |
| `get_history` | `minutes` (default 10), `points` (default 30) | recent V/A/W, energy, charge and temperature, averaged into at most `points` rows; up to 1440 minutes, from the 5 min averages where the fine history doesn't reach |
| `set_remote_control` | `enabled` | take over the PSU (keypad locked) or release it for front-panel use |

The write tools are marked as destructive (`destructiveHint`). Most clients then ask you before
running them. The server also tells the assistant to agree the voltage and current with you
before switching the output on, and to check the result with `get_status`. Invalid values are
refused with a message the assistant can act on (`isError`).

### Settings

```yaml
riden_web:
  mcp:
    read_only: false   # true: only get_status, list_presets and get_history
    max_voltage: 24V   # optional: refuse higher voltage setpoints (also in presets, and recalls of such presets)
    max_current: 3A    # optional: the same for current
```

These are the firmware's defaults: the release firmware has MCP on, without caps. Change them on the page
under **Dongle → REST API and MCP**, without a build: MCP on or off, read-only, and the highest voltage and
current. What you set there is stored on the dongle and wins over the YAML, until a [factory
reset](setup.md#factory-reset). The caps only apply to MCP. The REST API and the web page accept the model's full
range.

The same card turns the **REST API** off. Whatever is off answers 404; only `api/v1/certificate` stays. The page
and Home Assistant don't need either, but the Android app needs the REST API. Building without `mcp:` leaves the MCP server out for good.

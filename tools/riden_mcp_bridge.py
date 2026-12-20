#!/usr/bin/env python3
"""stdio bridge to the dongle's MCP server, for AI clients that only start local
(stdio) MCP servers. Clients that speak Streamable HTTP connect to
http://riden-xxxxxx.local/mcp directly and don't need this.

    python3 riden_mcp_bridge.py http://riden-xxxxxx.local/mcp

Reads JSON-RPC messages, one per line, from stdin, POSTs each to the dongle and
writes the replies to stdout. Python 3.8+, standard library only. If the web UI
has a login, set RIDEN_USER and RIDEN_PASSWORD.
"""

import base64
import json
import os
import sys
import urllib.error
import urllib.request


def header_value(text):
    """Mcp-Name value: plain ASCII as is, anything else Base64-encoded."""
    if text.isascii() and text.isprintable() and text == text.strip() and not text.startswith("=?base64?"):
        return text
    return "=?base64?" + base64.b64encode(text.encode()).decode() + "?="


def main():
    if len(sys.argv) != 2 or not sys.argv[1].startswith(("http://", "https://")):
        sys.exit("usage: riden_mcp_bridge.py http://riden-xxxxxx.local/mcp")
    url = sys.argv[1]
    auth = None
    if os.environ.get("RIDEN_USER"):
        pair = f"{os.environ['RIDEN_USER']}:{os.environ.get('RIDEN_PASSWORD', '')}"
        auth = "Basic " + base64.b64encode(pair.encode()).decode()
    negotiated = None  # protocol version from a 2025-xx initialize

    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            msg = json.loads(line)
        except ValueError:
            continue
        headers = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream"}
        if auth:
            headers["Authorization"] = auth
        method = msg.get("method") if isinstance(msg, dict) else None
        params = msg.get("params") if isinstance(msg, dict) and isinstance(msg.get("params"), dict) else {}
        meta = params.get("_meta") if isinstance(params.get("_meta"), dict) else {}
        version = meta.get("io.modelcontextprotocol/protocolVersion")
        if version:
            headers["MCP-Protocol-Version"] = str(version)
            if method:
                headers["Mcp-Method"] = method
            if method == "tools/call" and isinstance(params.get("name"), str):
                headers["Mcp-Name"] = header_value(params["name"])
        elif negotiated and method != "initialize":
            headers["MCP-Protocol-Version"] = negotiated

        req = urllib.request.Request(url, data=line.encode(), headers=headers, method="POST")
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                body = r.read()
        except urllib.error.HTTPError as e:
            body = e.read()
            if not body.strip().startswith(b"{") or b'"jsonrpc"' not in body:
                body = b""
                if isinstance(msg, dict) and "id" in msg:
                    body = json.dumps({"jsonrpc": "2.0", "id": msg["id"],
                                       "error": {"code": -32000, "message": f"dongle: HTTP {e.code}"}}).encode()
        except (urllib.error.URLError, OSError) as e:
            body = b""
            if isinstance(msg, dict) and "id" in msg:
                body = json.dumps({"jsonrpc": "2.0", "id": msg["id"],
                                   "error": {"code": -32000, "message": f"dongle not reachable: {e}"}}).encode()
        if not body.strip():
            continue  # 202 Accepted (a notification)
        if method == "initialize":
            try:
                negotiated = json.loads(body)["result"]["protocolVersion"]
            except (ValueError, KeyError, TypeError):
                pass
        sys.stdout.write(body.decode().strip() + "\n")
        sys.stdout.flush()


if __name__ == "__main__":
    main()

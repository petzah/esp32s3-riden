"""Minimal MCP stdio client for the KiCad MCP server running in the kicad-mcp container.

  python3 mcpc.py tools [filter]          list tools (name: description)
  python3 mcpc.py schema <tool>           show a tool's input schema
  python3 mcpc.py call <tool> '<json>'    call a tool with JSON arguments
  python3 mcpc.py batch <file.json>       run [[tool, {args}], ...] in one session
"""
import json, subprocess, sys

CMD = ["docker", "exec", "-i", "-w", "/work", "kicad-mcp", "mcp-server-kicad"]

class Client:
    def __init__(self):
        self.p = subprocess.Popen(CMD, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        self.n = 0
        self.req("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "cli", "version": "1"}})
        self.send({"jsonrpc": "2.0", "method": "notifications/initialized"})

    def send(self, msg):
        self.p.stdin.write(json.dumps(msg) + "\n"); self.p.stdin.flush()

    def req(self, method, params):
        self.n += 1
        self.send({"jsonrpc": "2.0", "id": self.n, "method": method, "params": params})
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise SystemExit("server closed")
            msg = json.loads(line)
            if msg.get("id") == self.n:
                if "error" in msg:
                    return {"error": msg["error"]}
                return msg["result"]

    def tools(self):
        return self.req("tools/list", {})["tools"]

    def call(self, name, args):
        r = self.req("tools/call", {"name": name, "arguments": args})
        if "error" in r:
            return "ERROR " + json.dumps(r["error"])
        out = "\n".join(c.get("text", "") for c in r.get("content", []) if c.get("type") == "text")
        return ("TOOL ERROR: " if r.get("isError") else "") + out

def main():
    c = Client()
    cmd = sys.argv[1]
    if cmd == "tools":
        flt = sys.argv[2] if len(sys.argv) > 2 else ""
        for t in c.tools():
            if flt in t["name"]:
                print(f"{t['name']}: {(t.get('description') or '').splitlines()[0][:150]}")
    elif cmd == "schema":
        t = next(t for t in c.tools() if t["name"] == sys.argv[2])
        print(t.get("description", "")); print(json.dumps(t["inputSchema"], indent=1))
    elif cmd == "call":
        print(c.call(sys.argv[2], json.loads(sys.argv[3]) if len(sys.argv) > 3 else {}))
    elif cmd == "batch":
        for name, args in json.load(open(sys.argv[2])):
            print(f"### {name}"); print(c.call(name, args))
    c.p.stdin.close(); c.p.wait()

if __name__ == "__main__":
    main()

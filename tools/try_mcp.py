#!/usr/bin/env python3
"""A stand-in AI app: drives akriti-mcp the way Claude does, without any AI service.

  tools/try_mcp.py path/to/akriti-mcp [--old] [--name NAME] [--server-arg X ...] tool '{"json": "arguments"}' [tool '{...}' ...]

--server-arg is passed to the server, for example --server-arg --files --server-arg /tmp/jobs.

Prints each answer; pictures are saved next to the working directory as view-N.png.
"""
import base64
import json
import subprocess
import sys

args = sys.argv[1:]
old = "--old" in args
if old:
    args.remove("--old")
name = "try-mcp"
if "--name" in args:
    i = args.index("--name")
    name = args[i + 1]
    del args[i:i + 2]
extra = []
while "--server-arg" in args:
    i = args.index("--server-arg")
    extra.append(args[i + 1])
    del args[i:i + 2]
server, calls = args[0], args[1:]
p = subprocess.Popen([server, *extra], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding="utf-8")
meta = {"io.modelcontextprotocol/protocolVersion": "2026-07-28",
        "io.modelcontextprotocol/clientInfo": {"name": name, "version": "1"},
        "io.modelcontextprotocol/clientCapabilities": {}}
n = 0


def ask(method, params=None, notify=False):
    global n
    m = {"jsonrpc": "2.0", "method": method, "params": params or {}}
    if not old:
        m["params"]["_meta"] = meta
    if not notify:
        n += 1
        m["id"] = n
    p.stdin.write(json.dumps(m) + "\n")
    p.stdin.flush()
    if notify:
        return None
    r = json.loads(p.stdout.readline())
    assert r["id"] == n, r
    return r


if old:
    r = ask("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": name, "version": "1"}})
    print("connected:", r["result"]["serverInfo"], r["result"]["protocolVersion"])
    ask("notifications/initialized", notify=True)
else:
    print("connected:", ask("server/discover")["result"]["supportedVersions"])
print("tools:", ", ".join(t["name"] for t in ask("tools/list")["result"]["tools"]))
offered = ask("prompts/list")["result"]["prompts"]
print("prompts:", ", ".join(x["title"] for x in offered))
for x in offered:
    assert ask("prompts/get", {"name": x["name"]})["result"]["messages"][0]["content"]["text"]
pictures = 0
for tool, a in zip(calls[::2], calls[1::2]):
    r = ask("tools/call", {"name": tool, "arguments": json.loads(a)})
    print(f"\n== {tool} {a[:200]}")
    if "error" in r:
        print("ERROR", r["error"])
        continue
    print("isError:", r["result"]["isError"])
    for c in r["result"]["content"]:
        if c["type"] == "image":
            pictures += 1
            with open(f"view-{pictures}.png", "wb") as f:
                f.write(base64.b64decode(c["data"]))
            print(f"picture saved as view-{pictures}.png")
        else:
            print(c["text"][:3000])
p.stdin.close()
print("\nserver exit code:", p.wait(5))

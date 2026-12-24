#!/usr/bin/env python3
"""prune_dlls.py <bin folder> [objdump]: cmake installs every OpenCASCADE DLL; keep only those loaded."""
import pathlib, re, subprocess, sys

b = pathlib.Path(sys.argv[1])
objdump = sys.argv[2] if len(sys.argv) > 2 else "x86_64-w64-mingw32-objdump"
here = {f.name.lower(): f for f in b.glob("*.dll")}
queue = list(b.glob("*.exe")) + [f for n, f in here.items() if not n.startswith("libtk")]
seen = set()
while queue:
    out = subprocess.run([objdump, "-p", str(queue.pop())], capture_output=True, text=True).stdout
    for name in re.findall(r"DLL Name: (\S+)", out):
        key = name.lower()
        if key in here and key not in seen:
            seen.add(key)
            queue.append(here[key])
for name, f in here.items():
    if name.startswith("libtk") and name not in seen:
        f.unlink()
print(f"{len(seen)} DLLs kept")

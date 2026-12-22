#!/usr/bin/env python3
"""Fail if the headless core or the renderer use platform APIs or CPU intrinsics.

The core must build unchanged for x64 and ARM64 on Windows, Linux and macOS,
so it may not include operating-system, window-system or SIMD headers. Platform
code belongs in app/ (window, file dialogs) only.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
FORBIDDEN = [
    r"#\s*include\s*<windows\.h>", r"#\s*include\s*<winuser\.h>", r"#\s*include\s*<X11/", r"#\s*include\s*<Cocoa/",
    r"#\s*include\s*<[a-z]*intrin\.h>", r"#\s*include\s*<arm_neon\.h>", r"__m128", r"__m256", r"_mm_",
    r"\bGetModuleHandle\b", r"\bHWND\b", r"\b__declspec\b",
]
bad = []
for folder in ("core", "render", "python"):
    for f in (ROOT / folder).rglob("*"):
        if f.suffix not in {".cpp", ".hpp", ".h", ".cc", ".cxx"}:
            continue
        text = f.read_text(encoding="utf-8", errors="replace")
        for pat in FORBIDDEN:
            for m in re.finditer(pat, text):
                line = text.count("\n", 0, m.start()) + 1
                bad.append(f"{f.relative_to(ROOT)}:{line}: {m.group(0)}")
if bad:
    print("Platform-specific code found in portable layers:")
    print("\n".join(bad))
    sys.exit(1)
print("core, render and python are free of platform APIs and CPU intrinsics")

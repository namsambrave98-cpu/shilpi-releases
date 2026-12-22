"""Make openNURBS build with MinGW-w64 (it targets MSVC on Windows).

openNURBS picks Windows APIs with `defined(ON_COMPILER_MSC)`. MinGW-w64 offers
the same Windows and secure-CRT APIs, so in source files we widen those tests
to include MinGW. Headers keep their MSVC-only tests (pragmas, declspecs).
Run with the openNURBS source folder as the argument; safe to run twice.
"""
import pathlib
import re
import sys

src = pathlib.Path(sys.argv[1])
marker = "/* akriti-mingw-patched */"
# Windows SDK headers are lower-case in MinGW-w64 and Linux file systems care.
HEADER_CASE = {"<Shlwapi.h>": "<shlwapi.h>", "<Shlobj.h>": "<shlobj.h>",
               "<Rpc.h>": "<rpc.h>", "<SDKDDKVer.h>": "<sdkddkver.h>"}
# ON_Xform's MSVC-only constructors are declared under an MSVC test in the header.
SKIP = {"opennurbs_xform.cpp"}
for f in sorted(src.glob("opennurbs_*.[ch]*")):
    text = f.read_text(encoding="utf-8", errors="surrogateescape")
    if marker in text:
        continue
    new = text
    for a, b in HEADER_CASE.items():
        new = new.replace(a, b)
    if f.suffix == ".cpp" and f.name not in SKIP:
        new = re.sub(r"defined\(\s*ON_COMPILER_MSC\s*\)", "(defined(ON_COMPILER_MSC) || defined(__MINGW32__))", new)
        new = re.sub(r"^(\s*)#\s*ifdef\s+ON_COMPILER_MSC\b", r"\1#if defined(ON_COMPILER_MSC) || defined(__MINGW32__)", new, flags=re.M)
        new = re.sub(r"^(\s*)#\s*ifndef\s+ON_COMPILER_MSC\b", r"\1#if !defined(ON_COMPILER_MSC) && !defined(__MINGW32__)", new, flags=re.M)
    if f.name == "opennurbs_uuid.cpp":
        new = new.replace('#include "opennurbs.h"', '#include "opennurbs.h"\n#if defined(__MINGW32__)\n#include <rpc.h>\n#endif', 1)
    if f.name == "opennurbs_system.h":
        # Clang targeting Windows (llvm-mingw) has no <uuid/uuid.h>; Windows uses rpc.h.
        new = new.replace("""#if defined(ON_RUNTIME_ANDROID) || defined(ON_RUNTIME_LINUX) || defined(ON_RUNTIME_WASM)
#include "android_uuid/uuid.h"
#else
#include <uuid/uuid.h>
#endif""", """#if defined(ON_RUNTIME_ANDROID) || defined(ON_RUNTIME_LINUX) || defined(ON_RUNTIME_WASM)
#include "android_uuid/uuid.h"
#elif !defined(ON_RUNTIME_WIN)
#include <uuid/uuid.h>
#endif""")
    if f.name == "opennurbs_internal_defines.h":
        # L#c (wide stringizing) is an MSVC extension.
        new = new.replace("#ifdef ON_RUNTIME_WIN\n#define PRIVATE_CHECK", "#if defined(ON_RUNTIME_WIN) && !defined(__MINGW32__)\n#define PRIVATE_CHECK")
    if new != text:
        f.write_text(marker + "\n" + new, encoding="utf-8", errors="surrogateescape")
cm = src / "CMakeLists.txt"
t = cm.read_text()
if "akriti-mingw" not in t:
    t = t.replace("target_compile_definitions(OpenNURBS PRIVATE OPENNURBS_EXPORTS)",
                  "if(NOT OPENNURBS_BUILD_STATIC) # akriti-mingw\n  target_compile_definitions(OpenNURBS PRIVATE OPENNURBS_EXPORTS)\nendif()")
    # MinGW-w64 import libraries are lower-case.
    t = t.replace("target_link_libraries(OpenNURBS PRIVATE Shlwapi Usp10)", "target_link_libraries(OpenNURBS PRIVATE shlwapi usp10)")
    t += """
if(MINGW) # akriti-mingw
  target_compile_definitions(OpenNURBS PUBLIC UNICODE _UNICODE WIN64)
  target_compile_options(OpenNURBS PRIVATE -UWIN32 -include ${AKRITI_OPENNURBS_COMPAT_HEADER} -Wno-unknown-pragmas)
  target_link_libraries(OpenNURBS PUBLIC rpcrt4 shlwapi usp10 ole32 uuid dwrite)
endif()
"""
    cm.write_text(t)
print("patched", src)

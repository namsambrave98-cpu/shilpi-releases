"""unpack_addon.py <Design-Studio-BIM-win-x64.zip> <folder>: unpacks the BIM add-on for a setup and checks it is whole.

Windows writes that zip with backslashes in its names. unzip reads most of it and silently leaves out the
modules and python folders, so every wall, slab and floor command was "Unknown command" (0.5.1, 0.6.0).
Every file is therefore written here by name, and the engine's modules are counted before a setup is made.
"""
import json
import pathlib
import sys
import zipfile


def main(archive, out):
    out = pathlib.Path(out)
    with zipfile.ZipFile(archive) as z:
        for info in z.infolist():
            name = info.filename.replace("\\", "/")
            parts = [p for p in name.split("/") if p]
            if name.startswith("/") or ".." in parts or (parts and ":" in parts[0]):
                sys.exit(f"unsafe name in the add-on: {info.filename!r}")
            target = out.joinpath(*parts)
            if name.endswith("/"):
                target.mkdir(parents=True, exist_ok=True)
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            data = z.read(info)
            target.write_bytes(data)
    check(out / "Lapin" / "resources")


def check(resources):
    product = json.loads((resources / "product.json").read_text(encoding="utf-8-sig"))
    missing = [m for m in product["engine"] if m != "core" and not (resources / "modules" / m / "module.json").is_file()]
    for m in product["engine"]:
        folder = resources / "modules" / m
        if (folder / "module.json").is_file():
            assembly = json.loads((folder / "module.json").read_text(encoding="utf-8-sig"))["assembly"]
            if not (folder / assembly).is_file():
                missing.append(f"{m}/{assembly}")
    if "scripting" in product["modules"] and not (resources / "python" / "lapinbim" / "__init__.py").is_file():
        missing.append("python/lapinbim")
    if missing:
        sys.exit("the add-on is not whole, missing: " + ", ".join(missing))
    print(f"BIM add-on: {len(product['engine']) - 1} modules in place")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])

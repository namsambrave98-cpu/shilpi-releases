"""The furniture and fixture models: fetched from the Sweet Home 3D libraries, converted to GLB.

Standard library only. The libraries are not kept in git: each is downloaded from its source and
checked against the SHA-256 in furniture.json. A model's mesh is converted from OBJ, turned and
scaled to the size its library states, simplified when heavy, and its materials gathered into
Lapin's material roles. Textures are not carried: Lapin colours a model by role.
"""
import array
import hashlib
import io
import json
import math
import pathlib
import posixpath
import re
import struct
import urllib.request
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent
MAX_TRIANGLES = 12000
MAX_GLB = 16 * 1024 * 1024

# Flat colours per role, so a model looks right in any GLB viewer too.
ROLE_COLOURS = {"body": (0.72, 0.6, 0.47, 1), "upholstery": (0.55, 0.58, 0.62, 1), "legs": (0.3, 0.24, 0.2, 1),
                "metal": (0.62, 0.64, 0.66, 1), "glass": (0.6, 0.78, 0.9, 0.35), "foliage": (0.25, 0.5, 0.2, 1),
                "pot": (0.62, 0.36, 0.22, 1)}


def settings(root=ROOT):
    return json.loads((root / "furniture.json").read_text(encoding="utf-8"))


def fetch(library, cache):
    """The library's zip, downloaded once, and refused unless it is the very file listed."""
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / f"{library['id']}.zip"
    if not path.exists():
        with urllib.request.urlopen(library["url"], timeout=600) as response:
            path.write_bytes(response.read())
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    if digest != library["sha256"]:
        path.unlink()
        raise ValueError(f"{library['id']}: the download is not the listed file (sha256 {digest})")
    with zipfile.ZipFile(path) as outer:
        inner = next(n for n in outer.namelist() if n.endswith(".sh3f"))
        return zipfile.ZipFile(io.BytesIO(outer.read(inner)))


def catalogue(sh3f):
    """The library's items, from its properties file."""
    items = {}
    for line in sh3f.read("PluginFurnitureCatalog.properties").decode("latin-1").splitlines():
        match = re.match(r"([A-Za-z]+)#(\d+)=(.*)", line)
        if match:
            items.setdefault(int(match[2]), {})[match[1]] = unescape(match[3])
    return [items[i] for i in sorted(items)]


def unescape(text):
    """A Java properties value: \\uXXXX and backslash escapes."""
    text = re.sub(r"\\u([0-9a-fA-F]{4})", lambda m: chr(int(m[1], 16)), text)
    return re.sub(r"\\(.)", r"\1", text).strip()


def left_out(item, rules):
    """Why an item is not shipped, or None."""
    if item.get("category") in rules["categories"]:
        return rules["categories"][item["category"]]
    if item.get("doorOrWindow") == "true":
        return rules["categories"]["Doors and windows"]
    name = item.get("name", "")
    for rule in rules["names"]:
        if re.search(rule["pattern"], name, re.IGNORECASE):
            return rule["why"]
    return None


def licence_of(item, library):
    stated = item.get("license", "")
    if stated not in library["licences"]:
        raise ValueError(f"{library['id']} / {item.get('name')}: unknown licence {stated!r}")
    return library["licences"][stated]


# ------------------------------------------------------------ reading the mesh

def materials(sh3f, path):
    found, name = {}, None
    try:
        text = sh3f.read(path).decode("latin-1")
    except KeyError:
        return found
    for line in text.splitlines():
        parts = line.split()
        if not parts:
            continue
        if parts[0] == "newmtl":
            name = " ".join(parts[1:])
            found[name] = {"alpha": 1.0}
        elif name and parts[0] == "d" and len(parts) > 1:
            found[name]["alpha"] = number(parts[-1], 1.0)
        elif name and parts[0] == "Tr" and len(parts) > 1:
            found[name]["alpha"] = 1.0 - number(parts[-1], 0.0)
    return found


def number(text, default):
    try:
        return float(text)
    except ValueError:
        return default


def role_of(material, alpha, item_name):
    text = f"{material}".lower()
    plant = re.search(r"plant|tree|flower|hedge|bush|palm|pine|cactus|fern|bamboo|ficus|yucca|willow|poplar|birch|maple|rose|lavender|bonsai", item_name, re.IGNORECASE)
    if 0.01 < alpha < 0.9 or re.search(r"glass|verre|vitre|mirror", text):
        return "glass"
    if re.search(r"leaf|leaves|foliage|feuille|blatt|grass|petal", text) or (plant and re.search(r"green|vert", text)):
        return "foliage"
    if plant and re.search(r"pot|terra|vase", text):
        return "pot"
    if re.search(r"metal|chrome|steel|inox|alumin|iron|brass|silver", text):
        return "metal"
    if re.search(r"fabric|cloth|cushion|tissu|leather|cuir|pillow|mattress|uphol|sheet|blanket", text):
        return "upholstery"
    if re.search(r"(^|_| )(leg|legs|pied|pieds|feet|foot)($|_| |\d)", text):
        return "legs"
    return "body"


def read_obj(sh3f, path, item_name):
    """(vertices, {role: [(a, b, c)]})."""
    text = sh3f.read(path).decode("latin-1")
    folder = posixpath.dirname(path)
    vertices, triangles, known, role = [], {}, {}, "body"
    for line in text.splitlines():
        parts = line.split()
        if not parts:
            continue
        key = parts[0]
        if key == "v":
            vertices.append((float(parts[1]), float(parts[2]), float(parts[3])))
        elif key == "f":
            corners = []
            for part in parts[1:]:
                i = int(part.split("/")[0])
                corners.append(i - 1 if i > 0 else len(vertices) + i)
            for k in range(1, len(corners) - 1):
                triangles.setdefault(role, []).append((corners[0], corners[k], corners[k + 1]))
        elif key == "usemtl":
            name = " ".join(parts[1:])
            role = role_of(name, known.get(name, {}).get("alpha", 1.0), item_name)
        elif key == "mtllib":
            known.update(materials(sh3f, posixpath.join(folder, " ".join(parts[1:]))))
    return vertices, triangles


def place(vertices, triangles, item):
    """Turned as the library says, then scaled to its stated size: x width, y height (up), z depth, in metres,
    centred on x and z and standing on y = 0."""
    if item.get("modelRotation"):
        r = [float(x) for x in item["modelRotation"].split()]
        vertices = [(r[0] * x + r[1] * y + r[2] * z, r[3] * x + r[4] * y + r[5] * z, r[6] * x + r[7] * y + r[8] * z) for x, y, z in vertices]
    used = {i for tris in triangles.values() for t in tris for i in t}
    if not used:
        raise ValueError("no triangles")
    low = [min(vertices[i][k] for i in used) for k in range(3)]
    high = [max(vertices[i][k] for i in used) for k in range(3)]
    size = [float(item[k]) / 100 for k in ("width", "height", "depth")]
    if not all(0 < s <= 50 and math.isfinite(s) for s in size):
        raise ValueError(f"its size is out of range: {size}")
    scale = [size[k] / (high[k] - low[k]) if high[k] - low[k] > 1e-9 else 0.0 for k in range(3)]
    shift = (-size[0] / 2, 0.0, -size[2] / 2)
    return [tuple((v[k] - low[k]) * scale[k] + shift[k] for k in range(3)) for v in vertices], size


# ------------------------------------------------------------ lighter meshes

def welded(vertices, triangles):
    """Points at the same place (to 0.1 mm) made one, unused ones dropped, flat triangles left out."""
    points, index, out = [], {}, {}
    for role, tris in triangles.items():
        kept, seen = [], set()
        for tri in tris:
            corners = []
            for i in tri:
                p = vertices[i]
                key = (round(p[0], 4), round(p[1], 4), round(p[2], 4))
                j = index.get(key)
                if j is None:
                    j = index[key] = len(points)
                    points.append(p)
                corners.append(j)
            a, b, c = corners
            if a == b or b == c or a == c:
                continue
            face = (a, b, c) if a < b and a < c else (b, c, a) if b < c else (c, a, b)
            if face in seen:
                continue
            seen.add(face)
            kept.append((a, b, c))
        if kept:
            out[role] = kept
    return points, out


def clustered(vertices, triangles, cell):
    """Points in the same cell of a grid merged at their mean."""
    cells, sums, remap = {}, [], []
    for p in vertices:
        key = (math.floor(p[0] / cell), math.floor(p[1] / cell), math.floor(p[2] / cell))
        j = cells.get(key)
        if j is None:
            j = cells[key] = len(sums)
            sums.append([0.0, 0.0, 0.0, 0])
        s = sums[j]
        s[0] += p[0]
        s[1] += p[1]
        s[2] += p[2]
        s[3] += 1
        remap.append(j)
    points = [(s[0] / s[3], s[1] / s[3], s[2] / s[3]) for s in sums]
    return points, {role: [tuple(remap[i] for i in t) for t in tris] for role, tris in triangles.items()}


def thinned(vertices, triangles, keep):
    """Leaves: merging points would erase them, so keep every n-th and enlarge it to cover the rest."""
    step = max(1, math.ceil(len(triangles) / keep))
    if step == 1:
        return vertices, triangles
    out, grow = [], math.sqrt(step)
    for tri in triangles[::step]:
        corners = [vertices[i] for i in tri]
        middle = [sum(c[k] for c in corners) / 3 for k in range(3)]
        start = len(vertices)
        vertices.extend(tuple(middle[k] + (c[k] - middle[k]) * grow for k in range(3)) for c in corners)
        out.append((start, start + 1, start + 2))
    return vertices, out


def lighter(vertices, triangles, size, limit=MAX_TRIANGLES):
    """At most about `limit` triangles: foliage thinned, the rest merged on an ever coarser grid."""
    vertices, triangles = welded(vertices, triangles)
    if sum(map(len, triangles.values())) <= limit:
        return vertices, triangles
    if len(triangles.get("foliage", [])) > limit // 2:
        vertices, triangles["foliage"] = thinned(list(vertices), triangles["foliage"], limit // 2)
    largest = max(size)
    for cells in (300, 200, 140, 100, 70, 50, 36, 26):
        if sum(map(len, triangles.values())) <= limit:
            break
        rest = {r: t for r, t in triangles.items() if r != "foliage"}
        if not rest:
            break
        points, merged = clustered(vertices, rest, largest / cells)
        if "foliage" in triangles:
            base = len(points)
            points = points + list(vertices)
            merged["foliage"] = [tuple(base + i for i in t) for t in triangles["foliage"]]
        vertices, triangles = welded(points, merged)
    return vertices, triangles


# ------------------------------------------------------------ writing the GLB

def glb(vertices, triangles):
    """A binary glTF: one mesh, one primitive a role, the material named as the role."""
    blob, views, accessors, primitives, mats = bytearray(), [], [], [], []

    def view(data, target):
        while len(blob) % 4:
            blob.append(0)
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data), "target": target})
        blob.extend(data)
        return len(views) - 1

    for role in sorted(triangles):
        remap, points, indices = {}, array.array("f"), array.array("I")
        low, high = [math.inf] * 3, [-math.inf] * 3
        for tri in triangles[role]:
            for i in tri:
                j = remap.get(i)
                if j is None:
                    j = remap[i] = len(remap)
                    points.extend(vertices[i])
                indices.append(j)
        for k in range(3):
            column = points[k::3]
            low[k], high[k] = min(column), max(column)
        accessors.append({"bufferView": view(points.tobytes(), 34962), "componentType": 5126, "count": len(remap), "type": "VEC3", "min": low, "max": high})
        accessors.append({"bufferView": view(indices.tobytes(), 34963), "componentType": 5125, "count": len(indices), "type": "SCALAR"})
        colour = ROLE_COLOURS[role]
        material = {"name": role, "doubleSided": True, "pbrMetallicRoughness": {"baseColorFactor": list(colour), "metallicFactor": 0, "roughnessFactor": 0.8}}
        if colour[3] < 1:
            material["alphaMode"] = "BLEND"
        mats.append(material)
        primitives.append({"attributes": {"POSITION": len(accessors) - 2}, "indices": len(accessors) - 1, "material": len(mats) - 1})
    while len(blob) % 4:
        blob.append(0)
    doc = {"asset": {"version": "2.0", "generator": "Design Studio BIM Library"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
           "meshes": [{"primitives": primitives}], "materials": mats, "accessors": accessors, "bufferViews": views, "buffers": [{"byteLength": len(blob)}]}
    head = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    head += b" " * (-len(head) % 4)
    total = 12 + 8 + len(head) + 8 + len(blob)
    return b"".join([struct.pack("<4sII", b"glTF", 2, total), struct.pack("<I4s", len(head), b"JSON"), head,
                     struct.pack("<I4s", len(blob), b"BIN\x00"), bytes(blob)])


# ------------------------------------------------------------ the pack

PREDEFINED = (("SOFA", r"sofa|couch|futon"), ("CHAIR", r"chair|stool|seat|bench|puff"), ("DESK", r"desk"), ("TABLE", r"table"),
              ("BED", r"\bbed\b|crib|bunk"), ("SHELF", r"shel(f|ves)|bookcase|rack"))


def predefined(name):
    for value, pattern in PREDEFINED:
        if re.search(pattern, name, re.IGNORECASE):
            return value
    return "NOTDEFINED"


def slug(text):
    return re.sub(r"[^a-z0-9]+", "-", text.lower()).strip("-")[:48] or "model"


def convert(sh3f, item):
    """The item's GLB, its size [width, depth, height] in metres and the roles it uses."""
    vertices, triangles = read_obj(sh3f, item["model"].lstrip("/"), item["name"])
    vertices, size = place(vertices, triangles, item)
    vertices, triangles = lighter(vertices, triangles, size)
    if not triangles:
        raise ValueError("nothing left of the mesh")
    data = glb(vertices, triangles)
    if len(data) > MAX_GLB:
        raise ValueError(f"the model is {len(data)} bytes; Lapin takes 16 MB")
    return data, [round(size[0], 4), round(size[2], 4), round(size[1], 4)], sorted(triangles)


def build(out, cache, config=None, progress=print):
    """Writes out/models/<category>/<name>.glb and out/models/index.json; returns the index."""
    config = config or settings()
    entries, skipped, names = [], [], set()
    for library in config["libraries"]:
        sh3f = fetch(library, cache)
        for item in catalogue(sh3f):
            why = left_out(item, config["leftOut"])
            if why:
                skipped.append({"library": library["id"], "name": item.get("name"), "why": why})
                continue
            licence = licence_of(item, library)
            try:
                data, size, roles = convert(sh3f, item)
            except (ValueError, KeyError, IndexError) as error:
                skipped.append({"library": library["id"], "name": item.get("name"), "why": f"does not convert: {error}"})
                continue
            category = item["category"]
            name, n = item["name"], 2
            while (category, name.lower()) in names:
                name, n = f"{item['name']} {n}", n + 1
            names.add((category, name.lower()))
            file = f"models/{slug(category)}/{slug(library['id'])}-{slug(name)}.glb"
            (out / file).parent.mkdir(parents=True, exist_ok=True)
            (out / file).write_bytes(data)
            entry = {"name": name, "category": category, "file": file, "size": size, "predefined": predefined(name), "slots": {r: r for r in roles},
                     "author": item.get("creator", "").strip() or library["author"], "licence": licence, "source": library["page"], "library": library["id"]}
            if item.get("elevation"):
                entry["mount"] = round(float(item["elevation"]) / 100, 3)
            entries.append(entry)
        progress(f"{library['id']}: {sum(1 for e in entries if e['library'] == library['id'])} models")
    index = {"format": "shilpi-models", "version": 1,
             "changes": "Converted from OBJ to GLB, scaled to the stated size, heavy meshes simplified, textures not carried.",
             "models": entries, "leftOut": skipped}
    (out / "models").mkdir(parents=True, exist_ok=True)
    (out / "models" / "index.json").write_text(json.dumps(index, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    return index


def credits(index):
    lines = ["# Design Studio BIM Library: furniture and fixture models", "", index["changes"],
             "Models under the Free Art License 1.3 stay under it, converted or not; the originals are at the address given.", "",
             "Licences: CC0-1.0 https://creativecommons.org/publicdomain/zero/1.0/ ; CC-BY-3.0 https://creativecommons.org/licenses/by/3.0/ ;",
             "CC-BY-3.0-US https://creativecommons.org/licenses/by/3.0/us/ ; LAL-1.3 (Free Art License) https://artlibre.org/licence/lal/en/", ""]
    groups = {}
    for m in index["models"]:
        groups.setdefault((m["author"], m["licence"], m["source"]), []).append(m["name"])
    for (author, licence, source), names in sorted(groups.items()):
        lines += [f"## {author} ({licence})", "", f"From {source}", "", ", ".join(sorted(names)), ""]
    return "\n".join(lines)

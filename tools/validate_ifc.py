"""Check an IFC file Akriti wrote, using IfcOpenShell (LGPL-3.0, a developer tool only;
Akriti itself does not ship or link it). Usage: python3 tools/validate_ifc.py model.ifc"""
import sys

import ifcopenshell
import ifcopenshell.geom
import ifcopenshell.util.element as ue
import ifcopenshell.validate

f = ifcopenshell.open(sys.argv[1])
log = ifcopenshell.validate.json_logger()
ifcopenshell.validate.validate(f, log)
print(f"{f.schema}: {len(log.statements)} schema issues")
for s in log.statements[:20]:
    print("  ", s)
st = ifcopenshell.geom.settings()
st.set("use-world-coords", True)
for e in f.by_type("IfcElement"):
    v = ifcopenshell.geom.create_shape(st, e).geometry.verts
    z = v[2::3]
    print(f"{e.is_a():24} {e.Name:20} storey={ue.get_container(e).Name:14} z={min(z):.3f}..{max(z):.3f} m")
sys.exit(1 if log.statements else 0)

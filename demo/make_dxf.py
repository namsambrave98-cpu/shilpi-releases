import ezdxf
from ezdxf import units
doc = ezdxf.new("R2010", setup=False)
doc.units = units.MM
for name, colour in [("A-WALL", 7), ("A-FLOOR", 3), ("S-COLS", 1), ("A-DOOR", 4)]:
    doc.layers.add(name, color=colour)
m = doc.modelspace()
def line(layer, a, b): m.add_line(a, b, dxfattribs={"layer": layer})
def outline(layer, pts): m.add_lwpolyline(pts, close=True, dxfattribs={"layer": layer})
# outer walls, then two inner walls with a gap for each door
for a, b in [((0, 0), (10000, 0)), ((10000, 0), (10000, 7000)), ((10000, 7000), (0, 7000)), ((0, 7000), (0, 0)),
             ((6000, 0), (6000, 2600)), ((6000, 3600), (6000, 7000)), ((0, 4000), (2400, 4000)), ((3400, 4000), (6000, 4000))]:
    line("A-WALL", a, b)
outline("A-FLOOR", [(0, 0), (10000, 0), (10000, 7000), (0, 7000)])
for x, y in [(0, 0), (6000, 0), (10000, 0), (0, 7000), (6000, 7000), (10000, 7000)]:
    outline("S-COLS", [(x - 150, y - 150), (x + 150, y - 150), (x + 150, y + 150), (x - 150, y + 150)])
for c, r, a0, a1, end in [((6000, 2600), 1000, 90, 180, (5000, 2600)), ((2400, 4000), 1000, 0, 90, (2400, 5000))]:
    m.add_arc(c, r, a0, a1, dxfattribs={"layer": "A-DOOR"})
    line("A-DOOR", c, end)
doc.saveas("demo/house.dxf")

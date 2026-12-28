# Fabrication profiles with Python: a slotted panel, its flat profile, and DXF for the laser.
#   design-studio-cli script examples/profiles.py -o profiles.dxf
import akriti as ak

ak.layer("Panels", "#b07a3c")
panel = ak.box((0, 0, 0), (800, 300, 12))
# Four slots, 12 mm wide and half the panel deep, for egg-crate joints.
for i in range(4):
    x = 100 + i * 200
    slot = ak.box((x - 6, 150, -1), (x + 6, 301, 13))
    ak.difference(panel, [slot])
ak.set_name(panel, "Rib A")
ak.set_user_text(panel, "Material", "12 mm birch ply")

ak.layer("Cut", "#d03020")
profile = ak.flat_profile(panel)
print("panel volume", round(ak.volume(panel) / 1000, 1), "cm3")
print("cut length", round(ak.length(profile), 1), "mm")

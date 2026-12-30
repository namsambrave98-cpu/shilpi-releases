"""Writes docs/COMMANDS.md from the commands themselves: commands_md.py path/to/akriti-cli"""
import os, subprocess, sys
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
rows = []
for line in subprocess.run([sys.argv[1], 'commands', 'table'], capture_output=True, text=True).stdout.splitlines():
    name, aliases, group, persona, text = line.split('\t')
    rows.append((name, aliases, persona, text.replace('|', '\\|')))
rows.sort(key=lambda r: r[0].lower())
head = '''# Commands

Every command can be typed (with its arguments on the same line), picked from a tool palette or the radial menu, or run from Python with `ak.run("...")`. Aliases are listed with each command. Commands about the screen itself (views, panels, windows) are in the user guide.

| Command | Aliases | Persona | What it does |
|---|---|---|---|
'''
# Typed while a mesh is being sculpted: the Sculpt screen takes these itself, so they are not in the table.
sculpting = [
    ('ShowAll, VisInvert, VisGrow, VisShrink', 'Show everything; swap shown and hidden; one ring of faces more or less'),
    ('DeleteHidden', 'Take the hidden faces away'),
    ('GroupVisible, GroupMasked, AutoGroups, GroupsByNormals [degrees], GroupsByCreases', 'Make polygroups'),
    ('WrapGroups [gap]', 'Strokes stay on the polygroup they begin on and close round the others instead of passing through them; again to switch it off'),
    ('GroupNew [name], GroupPaint n, GroupName n name', 'Make a polygroup and paint it; paint more into one; name one'),
    ('GroupMerge n m ..., GroupHide n, GroupShow n', 'Put polygroups into the first one named; hide or show one'),
    ('GroupLift n', 'Raise a polygroup that sinks into others until it rests on them'),
    ('BrushFalloff Smooth|Sphere|Root|Sharp|Linear|Constant|Own', 'How the brush fades from its middle to its rim'),
    ('Accumulate', 'Whether a stroke piles up, or goes no farther than one stamp'),
    ('AutoMask Part|Group|Rim|Reach', 'Keep strokes to the part or polygroup they began on, off open edges, or to what the brush reaches along the surface'),
    ('PlaneOffset -0.5..0.5', 'Lift or lower the plane of the clay, scrape and flatten brushes'),
    ('SaveBrush name, LoadBrush name, DeleteBrush name', 'Keep the brush and its settings under a name'),
    ('Deform form amount [X|Y|Z]', 'Smooth, Relax, Inflate, Polish, PolishByFeatures, Sharpen, Noise, Bend, Twist, Taper or Stretch, -100..100, on all points not masked'),
    ('SurfaceNoise amount [size]', 'Noise over the surface, from the brush\'s alpha when it has one'),
    ('SculptNewScreen', 'Switch between the sculpt screen and the one before it, until the program is closed'),
    ('SculptGizmo', 'Arrows, rings and boxes that move, turn and size the points not masked'),
    ('ProjectFrom [distance]', 'Take the shape of the other meshes shown, where they lie near'),
    ('MorphStore, MorphSwitch, MorphDelete', 'Keep the shape to switch to or brush back towards (Morph brush)'),
    ('LayerNew [name], LayerStop, LayerRecord n, LayerStrength n percent, LayerBake n, LayerDelete n', 'Detail kept apart, with a strength each'),
    ('CreaseByAngle [degrees], CreasePG, UnCreaseAll', 'Mark edges that stay sharp: by angle, by polygroup borders, or none'),
    ('MaskClear, MaskAll, MaskInvert, MaskBlur, MaskSharpen, MaskGrow, MaskShrink', 'Change the mask'),
    ('MaskByCavity, MaskBySmoothness, MaskBorders, MaskGroupBorders, MaskCreases', 'Make a mask from the shape'),
    ('SculptThickness [wall], SculptOffset [distance], OffsetPart [distance]', 'A wall; the surface moved out or in; only what is not masked moved'),
    ('Extract [thickness]', 'The masked faces copied out as a part of their own, with a wall'),
    ('FillHole [number] [Smooth, Flat or Bulged], FillMeshHoles, SculptCapFlat', 'Close one hole (the longest is 1), or all'),
    ('SculptCut, DeleteSide [X, Y, Z], Symmetrize [X, Y, Z], MirrorAndWeld [X, Y, Z]', 'Cut at a plane; drop a side; mirror one over the other; add the mirror image'),
    ('Weld, Unweld [degrees, Groups or Creases], SplitToParts', 'Join near points; part faces along lines; make each loose part an object'),
]
tail = '\n## Typed while sculpting\n\n| Command | What it does |\n|---|---|\n' + ''.join('| `%s` | %s |\n' % r for r in sculpting)
open(root + '/docs/COMMANDS.md', 'w').write(head + ''.join('| `%s` | %s | %s | %s |\n' % r for r in rows) + tail)
print(len(rows), 'commands')

# BIM persona plan

The BIM persona works on the same document as Draft and Model: an object is a
wall because its BIM component says `IfcWall`, not because it lives in a
separate model. That keeps one source of truth from fabrication drawings to
IFC hand-over.

## Done in 0.1

- Classes, levels, materials and properties on any object (`IfcClass`,
  `Level`, `Material`, `SetUserText`); quantity schedule by class, level and
  material (`Schedule`, BIM tab).
- Levels with elevations: `AddLevel`, `CurrentLevel`.
- First building elements: `Wall` (along points, thickness centred, corners
  closed), `Slab` (closed outline, down from the level), `Column`.
- IFC4 export written by Design Studio itself (no extra library): project, site,
  building, storeys, elements with triangulated bodies, materials and property
  sets, stable GlobalIds. Checked with IfcOpenShell's validator
  (`tools/validate_ifc.py`): no schema issues, elements on the right storeys.

## Next, in order

1. **Openings, doors and windows** hosted in walls: an IfcOpeningElement cut
   from the wall with a door or window placed in it, moving with the wall.
2. **Walls that stay parametric**: keep the wall's path, thickness and height
   so editing them rebuilds the wall (the node graph already does this kind of
   rebuild; walls become built-in nodes).
3. **IFC import** through IfcOpenShell (LGPL-3.0, linked dynamically like
   OpenCASCADE), so consultants' models come in as classified objects.
4. **Swept and extruded IFC bodies** (IfcExtrudedAreaSolid) for walls, slabs
   and columns instead of triangles, so other tools can edit them.
5. **Plans from levels**: a sheet view per level, cut at a height, using the
   Draft persona's sheets and title block.
6. **Link to a product database**: product IDs on objects (user text works today) and
   schedules that match its products.

## Out of scope for now

Energy analysis, MEP routing and clash detection belong to specialist tools;
Design Studio will hand them IFC.

# Electrical, plumbing and other services in BIM

Lapin's own MEP tools stay as they are. Design Studio's patches `lapin-addon/patches/0003-mep-families.patch` and `0005-mep-drafting.patch` add what follows
(engine: `engine/src/Modules/Mep/Lapin.Mep/Studio/`, window: `ui/src/modules/mep/studio/`).

## In the MEP tab, group Automatic

| Button | What it does |
|---|---|
| Connect fixtures | Joins every fixture, light, socket, machine, air conditioner and data outlet of a floor, some rooms or a selection to its source. A window first shows the runs on the plan, what will be added, and what cannot be joined and why. One Undo takes it all back. |
| Apply sizes | Lists what the calculations would change (pipes, drains, ducts, cables, breakers, main switches), from what to what, and writes the ticked ones. |
| Boards and phases | Each board way by way: breaker, cable, points, load on R, Y and B, checks. Balance the phases, or fix a circuit to one. |
| Single-line diagram | Draws the boards, meters, breakers and circuits on a view of its own, anew each time. |

Board schedule is in Schedules.

- Runs go round the walls (or the short way), drains fall to the stack, circuits are ordered so that the cable is short.
- Missing sources (meter, board, stack, geyser, water entry) are added when "Add what is missing" is ticked, and named in the window.
- New equipment that connects: pumps, tanks, geysers, softeners, heat pumps, split and cassette air conditioners, DG sets, UPS, inverters,
  transformers, EV chargers, sub-boards, fans, washing machines, dishwashers and more (`BuildingEquipment.cs`), under Place.
- "India" starting values: 230/415 V, 40 °C, cables in conduit, the usual breakers and pipes. They are indicative and
  copy no table of a standard: **an engineer has to check the result**.

## Drafting (patch 0005-mep-drafting)

**Services panel** (MEP tab, Services; on the right, beside Properties). Every service as a tree: discipline, service, system, fixtures.

- The eye shows or hides a layer in the view in front, Alt-click shows only it. Halftone and colour are per view too.
- A click selects, a double click finds it. A red number is what a system leaves open.
- "Open a services plan" makes this floor's water, drainage, power, lighting or air plan the first time and opens it after. "Make all" makes them for every floor, with a 3D view of each.
- Colour by system, size, flow, speed or material, with a key. Pipes and ducts as one line or at their width. Wiring as laid, or as arcs with a tick for each conductor and an arrow to the board.
- Check lists open ends, fixtures with no water or power, flat or uphill drains, sizes too small, overloaded circuits and boards, and runs going through each other. Where there is one right answer, a button does it.

**Drawing.** Select a fixture: each free connection shows a plus on the plan. Click it and draw; a click on a pipe joins it with the corner it needs, drains at 45°.
The Run tool's bar has the system, the type, the size and a drain's slope. A run started on a pipe or a connection takes its system.

**Types.** 16 ready ones (CPVC, uPVC, PP-R, GI, copper, PEX, black steel, fire, SWR, sewer, GI duct, spiral and flexible duct, PVC and steel conduit, refrigerant pair):
material, sizes, how it turns (elbow, two 45°, bent, radius), branches (tee, Y junction, take-off, junction box) and joins. The body in 3D is made with those fittings.

**Fittings and valves.** Gate, ball, non-return, pressure reducing and air valves, strainer, gauge, P trap, gully trap, vent cowl, roof drain, volume and fire dampers,
silencer, duct connector, air handling unit, junction box. Dropped on a run they take its size and direction.

**Floors.** Riser puts a stack or a riser through every floor, a drain with its vent over the roof. Connect floors joins stacks in line, boards to the board that feeds them, and an upper floor's water meter to the main below.

**Isometric** draws a system with sizes, falls, names and floor levels on its own view. **Circuit from selection** puts picked points on a new circuit, breaker and cable sized.
**Pipe and fitting take-off** is in Schedules.

## From an AI app or a script

`bim.query('mep.planConnect', {storeyId})`, `bim.mep.connectFixtures({storeyId, standard:'india'})`, `bim.query('mep.planSizes')`,
`bim.mep.applySizes({})`, `bim.query('mep.boards')`, `bim.mep.balancePhases({boardId})`, `bim.mep.drawSingleLine({})`.
Drafting: `bim.query('mep.guide', {topic})` says the order of work (start, plumbing, electrical, air, views). Then `mep.runTypes`, `mep.setRunType`,
`mep.addRiser`, `mep.connectFloors`, `mep.circuitFrom`, `mep.makeViews`, `mep.setLayers`, `mep.setLook`, `mep.drawIsometric`, `mep.takeoff`, and
`mep.check`, whose findings carry the command that puts each right.
`see_view` with `bim:<floor or view name>` returns a picture of a BIM plan.

## Limits

- Connect fixtures works a floor at a time; Riser and Connect floors do what goes between them.
- Runs do not avoid beams or each other in height; Check says where two services meet, the clash check finds the beams.
- No families of your own with connectors yet, no fabrication parts, no panel schedule templates.
- Large ducts for central air conditioning are not planned.
- Nothing here was tried on a Windows PC yet.

## Tests

`StudioMepTests.cs` and `StudioMepDraftingTests.cs` in the engine, `ui/src/modules/mep/studio/services.test.ts`, and `tests/test_ai_bim.cpp` with a real engine.

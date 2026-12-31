# Electrical, plumbing and other services in BIM

Lapin's own MEP tools stay as they are. Design Studio's patches `lapin-addon/patches/0003-mep-families.patch` and `0005-mep-drafting.patch` add what follows
(engine: `engine/src/Modules/Mep/Lapin.Mep/Studio/`, window: `ui/src/modules/mep/studio/`).

## The ribbon

BIM mode's ribbon is laid out as Revit's: Architecture, Structure, Steel, Systems, Insert, Annotate, Analyze, Massing & Site, Collaborate, View, Manage and Modify,
with its panels, its names for the tools and its two-letter keys (DT duct, PI pipe, PX plumbing fixture, EW wire, LF lighting fixture, SL split…). Shilpi's further tabs
(Interior, Wood, Studio, Draft, Construction) come after. The icons are Lapin's own.

- Duct, Pipe, Wire and Conduit draw one kind of run each and list only that kind's systems; Pipe Accessory, Plumbing Fixture, Air Terminal, Mechanical Equipment, Electrical Equipment, Lighting Fixture and Device put down one category each.
- A selection opens a tab of its own (Modify | Pipes, Modify | Walls…) with what can be done to it.
- The bar under the ribbon has the active tool's or the selection's settings. The bar under a view has its scale, detail level, visual style, sun, crop and temporary hide.
- Tools with no place in Revit's ribbon are under their tab's More panel: none is taken away (a test counts them).
- View, User Interface, Interface… puts the old tabs and names back ("Tabs and tool names"). In other languages than English the tabs are Revit's and the tools keep their translated names.
- Where: `ui/src/app/revitTabs.ts` (what stands where, names, keys), `revitRibbon.ts`, `revitContext.ts`, `ui/src/platform/arrangement.ts`, `ui/src/modules/mep/studio/kindTools.tsx`.

## In the Systems tab, panel Layout

| Button | What it does |
|---|---|
| Generate Layout | Joins every fixture, light, socket, machine, air conditioner and data outlet of a floor, some rooms or a selection to its source. A window first shows the runs on the plan, what will be added, and what cannot be joined and why. One Undo takes it all back. |
| Duct/Pipe Sizing | Lists what the calculations would change (pipes, drains, ducts, cables, breakers, main switches), from what to what, and writes the ticked ones. |
| Panel Schedules (Analyze) | Each board way by way: breaker, cable, points, load on R, Y and B, checks. Balance the phases, or fix a circuit to one. |
| Single-line Diagram (Analyze) | Draws the boards, meters, breakers and circuits on a view of its own, anew each time. |

The list of panels is under View, Schedules.

- Water enters once and runs indoors along the walls (or the short way); "Pipes run" in the window puts them on the outside walls instead. An upper floor takes its water from a riser off the floor below. The stack stands indoors by the toilets, in a duct where there is one.
- Drains fall to the stack, circuits are ordered so that the cable is short.
- Missing sources (meter, board, stack, geyser, water entry) are added when "Add what is missing" is ticked, and named in the window.
- New equipment that connects: pumps, tanks, geysers, softeners, heat pumps, split and cassette air conditioners, DG sets, UPS, inverters,
  transformers, EV chargers, sub-boards, fans, washing machines, dishwashers and more (`BuildingEquipment.cs`), under the Systems tab's category tools.
- "India" starting values: 230/415 V, 40 °C, cables in conduit, the usual breakers and pipes. They are indicative and
  copy no table of a standard: **an engineer has to check the result**.

## Drafting (patch 0005-mep-drafting)

**System Browser** (Systems tab; on the right, beside Properties). Every service as a tree: discipline, service, system, fixtures.

- The eye shows or hides a layer in the view in front, Alt-click shows only it. Halftone and colour are per view too.
- A click selects, a double click finds it. A red number is what a system leaves open.
- "Open a services plan" makes this floor's water, drainage, power, lighting or air plan the first time and opens it after. "Make all" makes them for every floor, with a 3D view of each.
- Colour by system, size, flow, speed or material, with a key. Pipes and ducts as one line or at their width. Wiring as laid, or as arcs with a tick for each conductor and an arrow to the board.
- Check lists open ends, fixtures with no water or power, flat or uphill drains, sizes too small, overloaded circuits and boards, and runs going through each other. Where there is one right answer, a button does it.

**Drawing.** Select a fixture: each free connection shows a plus on the plan. Click it and draw; a click on a pipe joins it with the corner it needs, drains at 45°.
The Pipe, Duct and Wire tools' bar has the system, the type, the size and a drain's slope. A run started on a pipe or a connection takes its system.

**Types.** 16 ready ones (CPVC, uPVC, PP-R, GI, copper, PEX, black steel, fire, SWR, sewer, GI duct, spiral and flexible duct, PVC and steel conduit, refrigerant pair):
material, sizes, how it turns (elbow, two 45°, bent, radius), branches (tee, Y junction, take-off, junction box) and joins. The body in 3D is made with those fittings.

**Fittings and valves.** Gate, ball, non-return, pressure reducing and air valves, strainer, gauge, P trap, gully trap, vent cowl, roof drain, volume and fire dampers,
silencer, duct connector, air handling unit, junction box. Dropped on a run they take its size and direction.

**Names on a plan.** In a services plan a room's name steps aside to where symbols, pipes and wires leave it free, and is written smaller in a room narrower than its words; a name placed by hand stays. Circuit names (CU1 / L1) go to the nearest free place by their arrow home.

**Floors.** Pipe Riser puts a stack or a riser through every floor, a drain with its vent over the roof. Connect Levels joins stacks in line, and boards to the board that feeds them.

**Isometric View** draws a system with sizes, falls, names and floor levels on its own view. **Create Power Circuit** puts picked points on a new circuit, breaker and cable sized.
**Pipe and Fitting Take-off** is in Schedules.

## From an AI app or a script

`bim.query('mep.planConnect', {storeyId})`, `bim.mep.connectFixtures({storeyId, standard:'india'})`, `bim.query('mep.planSizes')`,
`bim.mep.applySizes({})`, `bim.query('mep.boards')`, `bim.mep.balancePhases({boardId})`, `bim.mep.drawSingleLine({})`.
Drafting: `bim.query('mep.guide', {topic})` says the order of work (start, plumbing, electrical, air, views). Then `mep.runTypes`, `mep.setRunType`,
`mep.addRiser`, `mep.connectFloors`, `mep.circuitFrom`, `mep.makeViews`, `mep.setLayers`, `mep.setLook`, `mep.drawIsometric`, `mep.takeoff`, and
`mep.check`, whose findings carry the command that puts each right.
`see_view` with `bim:<floor or view name>` returns a picture of a BIM plan.

## Limits

- Generate Layout works a floor at a time; Pipe Riser and Connect Levels do what goes between them.
- Runs do not avoid beams or each other in height; Check says where two services meet, the clash check finds the beams.
- No families of your own with connectors yet, no fabrication parts, no panel schedule templates.
- Large ducts for central air conditioning are not planned.
- Nothing here was tried on a Windows PC yet.

## Tests

`StudioMepTests.cs` and `StudioMepDraftingTests.cs` in the engine, `ui/src/modules/mep/studio/services.test.ts` and `kindTools.test.ts`, `ui/src/app/revitRibbon.test.ts`, and `tests/test_ai_bim.cpp` with a real engine.

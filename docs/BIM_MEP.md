# Electrical, plumbing and other services in BIM

Lapin's own MEP tools stay as they are. Design Studio's patch `lapin-addon/patches/0003-mep-families.patch` adds what follows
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

## From an AI app or a script

`bim.query('mep.planConnect', {storeyId})`, `bim.mep.connectFixtures({storeyId, standard:'india'})`, `bim.query('mep.planSizes')`,
`bim.mep.applySizes({})`, `bim.query('mep.boards')`, `bim.mep.balancePhases({boardId})`, `bim.mep.drawSingleLine({})`.
`see_view` with `bim:<floor or view name>` returns a picture of a BIM plan.

## Limits

- A floor at a time; risers between floors are not planned.
- Runs do not avoid beams or each other in height; use the clash check.
- Large ducts for central air conditioning are not planned.
- Nothing here was tried on a Windows PC yet.

## Tests

`StudioMepTests.cs` in the engine, and `tests/test_ai_bim.cpp` with a real engine.

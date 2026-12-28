// A small house in one file: the building, a 2D plan drawn over it, a node and a page to print.
//   design-studio-cli script examples/house.js -o house.akr -o house.ifc -o house.png -o plan.pdf
// Words after -- change it:  design-studio-cli script examples/house.js -o big.akr -- 10000 7000
const [L, W] = [+(args[0] || 8000), +(args[1] || 6000)]
const outline = [[0, 0], [L, 0], [L, W], [0, W], [0, 0]]

layer('Walls', {color: '#b0563a', current: true})
let walls = cad.Wall(outline, 230, 3000)
const door = cad.Box([L / 2 - 450, -200, 0], [L / 2 + 450, 200], 2100)
const window1 = cad.Box([L - 200, W / 3, 900], [L + 200, W / 3 + 1500], 1200)
walls = cad.BooleanDifference(walls, [door, window1])
walls.name = 'Outer walls'

layer('Slab', {color: '#888888', current: true})
cad.Slab(cad.Polyline(outline), 150)
layer('Columns', {current: true})
for (const x of [L / 3, 2 * L / 3]) cad.Column([x, W / 2], 300, 300, 3000)

draft.layer('Dimensions', {color: 'red', current: true})
draft.DIMSCALE(50)
draft.DIMLINEAR([0, 0], [L, 0], [L / 2, -900])
draft.DIMLINEAR([0, 0], [0, W], [-900, W / 2])
draft.layer('Text', {color: 'blue', current: true})
draft.TEXT([L / 3, W * 0.7], 250, 0, 'LIVING ROOM')

cad['-Layout']('Plan', 'A3', 'Landscape', 1)
cad.SetLayout('Model')
print('Walls', (walls.volume / 1e9).toFixed(2), 'm3')

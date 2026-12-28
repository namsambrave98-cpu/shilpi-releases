// Many versions of one part, each with a picture, and a table to compare them.
//   design-studio-cli script examples/variants.js -- out-folder
const folder = args[0] || '.'
const rows = ['name,thickness,holes,volume_cm3']
for (const t of [12, 18, 25])
  for (const n of [2, 4, 6]) {
    const name = `shelf-${t}-${n}`
    const holes = []
    for (let i = 0; i < n; i++) holes.push(cad.Cylinder([60 + i * 480 / (n - 1), 40, -1], 4, t + 2))
    const shelf = cad.BooleanDifference(cad.Box([0, 0, 0], [600, 300], t), holes)
    rows.push([name, t, n, (shelf.volume / 1000).toFixed(1)].join())
    exportTo(`${folder}/${name}.step`, {objects: [shelf]})
    picture(`${folder}/${name}.png`, {ids: [shelf], width: 640, height: 400})
    cad.Delete(shelf)
  }
writeText(`${folder}/shelves.csv`, rows.join('\n') + '\n')
rows.length - 1 + ' shelves'

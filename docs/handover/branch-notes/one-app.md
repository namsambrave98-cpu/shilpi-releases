# one-app: the 2D drawing and the 3D model are one file

Commit 285633c on main 1e384d8b (ref one-app). Ref main in this bundle also has
selection-boxes and command-testing merged (and with it mesh 0c66fb1).
Fetch: git fetch one-app.bundle one-app   (or main)

## Who holds what (app/src/onefile_app.cpp, core/src/onefile.cpp)
- App owns the file. Each drawing tab (DraftUi Drawing, with Drawing::key) has its own 3D model.
  App::doc_ is the model of drawing App::project_; the others wait in App::shelved_.
- App::switchProject(key) swaps models. App::joinSides(from) runs onefile::sync and must be called
  before reading the side that was not being used.
- Anything outside app that changes a Drawing while the 3D screen is up, or doc_ while the 2D screen
  is up, should call joinSides with the side it changed.

## What stays in step, and when
- On changing screen (setPersona), before saving, on opening: not on every edit.
- Model-space lines, arcs, circles, ellipses, polylines, splines, points <-> level curves at z = lift.
- Text, dimensions, leaders, hatches, inserts: shown in the model as locked geometry, edited in 2D.
- Solids, surfaces, meshes, tilted curves: model only; 2D shows them from above (Drawing::above, not pickable).
- Layers by name ("A::B" in the model is "A$B" in the drawing). Units: model mm, drawing insunits.
- Layout pages of the two sides are still separate.

## Files
- .akr: the model JSON as before plus top-level "extras": drawing (akd text), links, source (base64 DWG/DXF
  it came from). io::toAkrString / fromAkrString take and return extras. io::saveAkr alone writes NO drawing:
  use App::writeProject(path) from app code.
- Ctrl+S on a DWG/DXF/AKD file that has gained 3D objects asks for a .akr.
- Dirty: Document::contentCounter() (not changeCounter, which rises on selecting) or Drawing::dirty().

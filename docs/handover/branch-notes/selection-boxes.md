# selection-boxes

One commit on top of main 1e384d8b (ac3ecee). Merge:
git fetch selection-boxes.bundle selection-boxes && git merge FETCH_HEAD
Also applies with mesh's one commit (no shared lines expected).

Cause: ImGui 1.93 draws nothing for a rectangle given bottom-right first. New app/src/pick_box.hpp
(drawPickBox) orders the corners; used by the 3D box, 2D box, SelWindow/SelCrossing rectangle and the
mapping editor. Window: solid blue. Crossing: dashed green. Zoom window: always solid blue.
Any new drag rectangle drawn with ImGui should use it.

Checked by mouse under Xvfb at 100% and 200%, Linux only. Not run on Windows.

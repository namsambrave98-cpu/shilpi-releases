#include "audit.hpp"

void selectCases() {
  const std::string S =
      "Box 0,0 10,10 10; Plane 20,0 30,10; Line 40,0 50,0; Circle 60,0 5; Point 70,0; MeshBox 80,0 90,10 10; "
      "Text 100,0 A; DimAligned 120,0 130,0 125,5; Polyline 0,30 10,30 10,40 enter; Sphere 40,30,0 5";
  C("SelAll", S, "SelAll", "sel=$1,$2,$3,$4,$5,$6,$7,$8,$9,$10");
  C("SelCrv", S, "SelCrv", "sel=$3,$4,$9");
  C("SelPt", S, "SelPt", "sel=$5");
  C("SelMesh", S, "SelMesh", "sel=$6");
  C("SelText", S, "SelText", "sel=$7");
  C("SelDim", S, "SelDim", "sel=$8");
  C("SelAnnotation", S, "SelAnnotation", "sel=$7,$8");
  C("SelSrf", S, "SelSrf", "sel=$2,$10");  // a sphere is one surface, as in Rhino
  C("SelPolysrf", S, "SelPolysrf", "sel=$1");
  C("SelClosedPolysrf", S, "SelClosedPolysrf", "sel=$1");  // solids of several faces
  C("SelClosedSrf", S, "SelClosedSrf", "sel=$10");
  C("SelOpenSrf", S, "SelOpenSrf", "sel=$2");
  C("SelClosedCrv", S, "SelClosedCrv", "sel=$4");
  C("SelOpenCrv", S, "SelOpenCrv", "sel=$3,$9");
  C("SelLine", S, "SelLine", "sel=$3");
  C("SelPolyline", S, "SelPolyline", "sel=$9");
  C("SelClosedMesh", S, "SelClosedMesh", "sel=$6");
  C("SelOpenMesh", S + "; MeshPlane 0,60 10,70", "SelOpenMesh", "sel=$11");
  C("SelPlanarCrv", S, "SelPlanarCrv", "sel=$3,$4,$9");
  C("SelPlanarSrf", S, "SelPlanarSrf", "sel=$2");
  C("SelNone", S, "SelNone", "sel=none");
  C("SelLast", S, "SelLast", "sel=$10");
  C("SelBox", S, "SelBox -1,-1 15,15", "sel=$1");
  C("SelSmall", S, "SelSmall 1", "sel=$5");
  C("SelShortCrv", S, "SelShortCrv 11", "sel=$3");
  C("SelDup", "Line 0,0 10,0; Line 0,0 10,0; Line 5,5 6,6", "SelDup", "sel=$2");
  C("SelDupAll", "Line 0,0 10,0; Line 0,0 10,0; Line 5,5 6,6", "SelDupAll", "sel=$1,$2");
  C("SelID", S, "SelID 3", "sel=$3");
  C("SelName", S + "; SetName $3 Edge", "SelName Ed*", "sel=$3");
  C("SelColor", S, "SelColor #000000", "sel=$1,$2,$3,$4,$5,$6,$7,$8,$9,$10");
  C("SelLayer", S + "; ChangeLayer $3 enter Walls", "SelLayer Walls", "sel=$3");
  C("SelLinetype", S + "; SetLinetype $3 enter Dashed", "SelLinetype Dashed", "sel=$3");
  C("SelGroup", S + "; Group $1 $2 enter G1", "SelGroup G1", "sel=$1,$2");
  C("SelKey", S + "; SetUserText $3 enter Code A12", "SelKey Code", "sel=$3");
  C("SelKeyValue", S + "; SetUserText $3 enter Code A12", "SelKeyValue Code A*", "sel=$3");
  C("SelValue", S + "; SetUserText $3 enter Code A12", "SelValue A12", "sel=$3");
  C("SelChain", "Line 0,0 10,0; Line 10,0 10,10; Line 20,20 30,30", "SelChain $1", "sel=$1,$2");
  C("SelBoundary", "Rectangle -1,-1 20,20; Point 5,5; Point 40,40", "SelBoundary $1 Window", "sel=$2");
  C("SelVolumeSphere", S, "SelVolumeSphere 70,0 3", "sel=$5");
  C("SelVolumeObject", "Box -5,-5 5,5 10; Point 0,0,2; Point 20,0", "SelVolumeObject $1 enter", "sel=$2");
  C("SelVolumePipe", "Line 0,0 10,0; Point 5,1; Point 5,9", "SelVolumePipe $1 2 Inside", "sel=$2");
  C("Select", S, "Select $3 $4 enter", "sel=$3,$4");
  C("Invert", S, "Invert", "sel=$1,$2,$3,$4,$5,$6,$7,$8,$9,$10");
  C("SelHatch", "Rectangle 0,0 10,10; Hatch $1 enter", "SelHatch", "sel=$2");
  C("SelBlockInstance", "Line 0,0 1,0; Block $1 enter 0,0,0 A; Point 5,5", "SelBlockInstance", "sel=$1");
  C("SelBadObjects", S, "SelBadObjects", "sel=none");
  C("SelVisible", S, "SelVisible", "sel=$1,$2,$3,$4,$5,$6,$7,$8,$9,$10");

  C("Delete", S, "Delete $1 $2 enter", "N=8 gone=$1 gone=$2");
  C("Hide", S + "; Hide $1 enter", "SelAll", "sel=$2,$3,$4,$5,$6,$7,$8,$9,$10");
  C("Show", S + "; Hide $1 enter; Show", "SelAll", "sel=$1,$2,$3,$4,$5,$6,$7,$8,$9,$10");
  C("Isolate", S + "; Isolate $1 enter", "SelAll", "sel=$1");
  C("Unisolate", S + "; Isolate $1 enter; Unisolate", "SelAll", "sel=$1,$2,$3,$4,$5,$6,$7,$8,$9,$10");
  C("Lock", S + "; Lock $1 enter", "SelAll", "sel=$2,$3,$4,$5,$6,$7,$8,$9,$10");
  C("Unlock", S + "; Lock $1 enter; Unlock", "SelAll", "sel=$1,$2,$3,$4,$5,$6,$7,$8,$9,$10");
  C("IsolateLock", S + "; IsolateLock $1 enter", "SelAll", "sel=$1");
  C("Group", S + "; Group $1 $2 enter Group1", "SelGroup Group1", "sel=$1,$2");
  C("Ungroup", S + "; Group $1 $2 enter Group1; Ungroup $1 enter", "SelGroup Group1", "sel=none");
  C("AddToGroup", S + "; Group $1 $2 enter Group1; AddToGroup $3 enter $1", "SelGroup Group1", "sel=$1,$2,$3");
  C("RemoveFromGroup", S + "; Group $1 $2 $3 enter Group1; RemoveFromGroup $3 enter", "SelGroup Group1", "sel=$1,$2");
  C("SetGroupName", S + "; Group $1 $2 enter Group1; SetGroupName $1 Frame", "SelGroup Frame", "sel=$1,$2");
  C("Explode", "Rectangle 0,0 10,10", "Explode $1 enter", "N=4 l=40");
  C("JoinCopy", "Line 0,0 5,0; Line 5,0 10,0", "JoinCopy $1 $2 enter", "n=1 N=3 l=10");
  C("Layer", S, "Layer Walls #ff0000", "n=0");
  C("ChangeLayer", S + "; ChangeLayer $1 $2 enter Walls", "SelLayer Walls", "sel=$1,$2");
  C("CopyToLayer", "Line 0,0 5,0", "CopyToLayer $1 enter Walls", "n=1 N=2 l=5");
  C("-Layer", "Line 0,0 5,0; ChangeLayer $1 enter Walls; -Layer Off Walls", "SelAll", "sel=none");
  C("-Layer", "Line 0,0 5,0; ChangeLayer $1 enter Walls; -Layer Lock Walls", "SelAll", "sel=none");
  C("OneLayerOff", "Line 0,0 5,0; ChangeLayer $1 enter Walls; OneLayerOff Walls", "SelAll", "sel=none");
  C("OneLayerOn", "Line 0,0 5,0; ChangeLayer $1 enter Walls; OneLayerOff Walls; OneLayerOn Walls", "SelAll", "sel=$1");
  C("MatchLayer", "Line 0,0 5,0; Line 0,5 5,5; ChangeLayer $2 enter Walls; MatchLayer $1 enter $2", "SelLayer Walls", "sel=$1,$2");
  C("ChangeToCurrentLayer", "Line 0,0 5,0; ChangeLayer $1 enter Walls; ChangeToCurrentLayer $1 enter", "SelLayer Default", "sel=$1");
  C("SetLayerToObject", "Line 0,0 5,0; ChangeLayer $1 enter Walls; SetLayerToObject $1; Line 0,5 5,5", "SelLayer Walls", "sel=$1,$2");
  C("MatchProperties", "Line 0,0 5,0; Line 0,5 5,5; ChangeLayer $2 enter Walls; MatchProperties $1 enter $2 No No", "SelLayer Walls", "sel=$1,$2");
  C("PurgeLayers", "Layer Empty; Layer Default", "PurgeLayers", "");
  C("DupLayer", "Line 0,0 5,0; ChangeLayer $1 enter A; DupLayer A B Yes", "SelLayer B", "sel=$2");
  C("LayerState", "Layer Walls", "LayerState Save one", "");
  C("Undo", "Line 0,0 5,0; Line 0,5 5,5", "Undo", "N=1 gone=$2");
  C("Redo", "Line 0,0 5,0; Line 0,5 5,5; Undo", "Redo", "N=2");
  C("UndoMultiple", "Line 0,0 5,0; Line 0,5 5,5; Line 0,9 5,9", "UndoMultiple 2", "N=1");
  C("ClearUndo", "Line 0,0 5,0", "ClearUndo", "");
  C("Snapshots", "Line 0,0 5,0; Snapshots Save a; Move $1 enter 0,0,0 0,7,0", "Snapshots Restore a", "N=1 box=0,0,0,5,0,0");
  C("GetUserText", "Line 0,0 5,0; SetUserText $1 enter K V", "GetUserText $1 enter *", "out~K");
  C("History", "", "History Yes", "");
  // With history being recorded, a command that edits its own input must act once, not twice.
  C("ExtractMeshFaces", "History Yes; MeshBox 0,0 10,10 10", "ExtractMeshFaces $1.f(5,5,10) enter", "N=2 a=600");
  C("History", "History Yes; Line 0,0 10,0; Line 0,10 10,10; Loft $1 $2 enter No Straight", "Move $2 enter 0,0,0 0,10,0", "N=3 a=200");
  C("History", "", "History No", "");
  C("HistoryUpdate", "", "HistoryUpdate", "");
  C("SetName", "Line 0,0 5,0", "SetName $1 One", "");
}

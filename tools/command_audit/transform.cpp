#include "audit.hpp"

void transformCases() {
  const std::string B = "Box 0,0 10,20 30";  // 10 x 20 x 30
  C("Move", B, "Move $1 enter 0,0,0 5,6,7", "N=1 v=6000 box=5,6,7,15,26,37");
  C("Copy", B, "Copy $1 enter 0,0,0 50,0,0 80,0,0 enter", "n=2 N=3 v=12000 box=50,0,0,90,20,30 same=$1");
  C("Rotate", B, "Rotate $1 enter 0,0,0 90", "N=1 v=6000 box=-20,0,0,0,10,30");
  C("Rotate", B, "Rotate $1 enter Copy=Yes 0,0,0 180", "n=1 box=-10,-20,0,0,0,30 same=$1");
  C("Rotate", B, "Rotate $1 enter 0,0,0 10,0,0 0,10,0", "box=-20,0,0,0,10,30");
  C("Rotate3D", B, "Rotate3D $1 enter 0,0,0 1,0,0 90", "v=6000 box=0,-30,0,10,0,20");
  C("Scale", B, "Scale $1 enter 0,0,0 2", "v=48000 box=0,0,0,20,40,60 faces=6");
  C("Scale", B, "Scale $1 enter 0,0,0 10,0,0 25,0,0", "box=0,0,0,25,50,75");
  C("Scale", B, "Scale $1 enter 0,0,0 0.5", "v=750 box=0,0,0,5,10,15");
  // A slanted stretch of a filleted, joined solid stays a sound solid.
  C("Scale1D", "Cylinder 0,0,0 8 20; Cylinder 8,0,0 5 30; BooleanUnion $1 $2 enter; FilletEdge $L all 1", "Scale1D $L enter 0,0,0 2.5 1,1,0", "");
  C("Scale1D", B, "Scale1D $1 enter 0,0,0 2 1,0,0", "v=12000 box=0,0,0,20,20,30 faces=6");
  C("Scale1D", B, "Scale1D $1 enter 0,0,0 3 0,0,1", "v=18000 box=0,0,0,10,20,90");
  C("Scale1D", B, "Scale1D $1 enter 0,0,0 0,10,0 0,5,0", "v=3000 box=0,0,0,10,10,30");
  C("Scale1D", B, "Scale1D $1 enter 0,0,0 0,0,10 7,3,25", "v=15000 box=0,0,0,10,20,75");  // the second point rides the line
  C("Scale1D", "Cylinder 0,0,0 5 10", "Scale1D $1 enter 0,0,0 2 1,0,0", "v=1570.796 box=-10,-5,0,10,5,10 faces=3");
  C("Scale1D", "Sphere 0,0,0 5", "Scale1D $1 enter 0,0,0 2 0,0,1", "v=1047.198 box=-5,-5,-10,5,5,10");
  C("Scale2D", B, "Scale2D $1 enter 0,0,0 2", "v=24000 box=0,0,0,20,40,30 faces=6");
  C("Scale2D", "Cylinder 0,0,0 5 10", "Scale2D $1 enter 0,0,0 3", "v=7068.58 box=-15,-15,0,15,15,10");
  C("ScaleNU", B, "ScaleNU $1 enter 0,0,0 2 3 0.5", "v=18000 box=0,0,0,20,60,15 faces=6");
  C("ScaleByPlane", B, "ScaleByPlane $1 enter Plane=WorldTop 0,0,0 10,10,0 20,30,0", "v=36000 box=0,0,0,20,60,30");
  C("ScalePositions", B + "; Box 40,0 50,10 10", "ScalePositions $* 0,0,0 2", "box=5,5,5,95,30,45 v=7000");
  C("Mirror", B, "Mirror $1 enter Copy=Yes 0,0,0 0,1,0", "n=1 v=6000 box=-10,0,0,0,20,30 same=$1");
  C("Mirror", B, "Mirror $1 enter Copy=No 0,0,0 1,0,0", "N=1 box=0,-20,0,10,0,30");
  C("Orient", B, "Orient $1 enter 0,0,0 10,0,0 100,0,0 100,10,0", "N=1 v=6000 box=80,0,0,100,10,30");
  C("Orient", B, "Orient $1 enter Copy=Yes Scale=3D 0,0,0 10,0,0 100,0,0 120,0,0", "n=1 v=48000 box=100,0,0,120,40,60");
  C("Orient3Pt", B, "Orient3Pt $1 enter 0,0,0 10,0,0 0,20,0 100,0,0 100,10,0 80,0,0", "v=6000 box=80,0,0,100,10,30");
  C("Array", B, "Array $1 enter 3 2 1 15 25", "n=5 N=6 v=30000 box=0,0,0,40,45,30");
  C("Array", B, "Array $1 enter 2 2 2 15 25 40", "n=7 N=8 box=0,0,0,25,45,70");
  C("ArrayLinear", B, "ArrayLinear $1 enter 4 0,0,0 20,0,0", "n=3 N=4 box=20,0,0,70,20,30");
  C("ArrayPolar", "Box 10,-1 12,1 3", "ArrayPolar $1 enter 0,0,0 4 360", "n=3 N=4 v=36 box=-12,-12,0,1,12,3");
  C("ArrayPolar", "Point 10,0,0", "ArrayPolar $1 enter 0,0,0 3 180", "n=2 box=-10,0,0,0,10,0");
  C("ArrayCrv", "Box -1,-1 1,1 2; Line 0,0,0 40,0,0", "ArrayCrv $1 enter $2 5", "n=4 box=9,-1,0,41,1,2 same=$1");
  C("ArrayCrvOnSrf", "Point 0,0,0; Line 0,0,0 40,0,0; Plane -10,-10 50,10", "ArrayCrvOnSrf $1 enter 0,0,0 $2 $3 5", "n=5 box=0,0,0,40,0,0");
  C("ProjectToCPlane", "Line 0,0,5 10,0,15", "ProjectToCPlane $1 enter Yes", "N=1 l=10 box=0,0,0,10,0,0");
  C("ProjectToCPlane", "Line 0,0,5 10,0,15", "ProjectToCPlane $1 enter No", "n=1 N=2 box=0,0,0,10,0,0 same=$1");
  C("SetPt", "Point 1,2,3; Point 4,5,6", "SetPt $* XSet=No YSet=No ZSet=Yes 0,0,9", "box=1,2,9,4,5,9");
  C("Align", B + "; Box 30,40 35,45 5", "Align $* Left enter", "box=0,40,0,5,45,5 same=$1");
  C("Align", B + "; Box 30,40 35,45 5", "Align $* Bottom enter", "box=30,0,0,35,5,5 same=$1");
  C("Distribute", "Box 0,0 2,2 2; Box 3,0 5,2 2; Box 20,0 22,2 2", "Distribute $* XAxis", "box=10,0,0,12,2,2");
  C("Shear", B, "Shear $1 enter 0,0,0 0,20,0 45", "v=6000");
  C("Shear", "Box 0,0 10,10 10", "Shear $1 enter 0,0,0 0,10,0 45", "v=1000 faces=6");
  C("Stretch", B, "Stretch $1 enter 0,0,0 10,0,0 2", "v=12000 box=0,0,0,20,20,30");
  C("Stretch", "Box 0,0 30,10 10", "Stretch $1 enter 10,0,0 20,0,0 3", "v=5000 box=0,0,0,50,10,10");
  C("Taper", "Box -5,-5 5,5 20", "Taper $1 enter 0,0,0 0,0,20 5 2.5", "box=-5,-5,0,5,5,20 v=1166.67");
  C("Twist", "Box -5,-5 5,5 20", "Twist $1 enter 0,0,0 0,0,20 90", "box=-7.0711,-7.0711,0,7.0711,7.0711,20");
  C("Bend", "Box 0,-1,-1 50,1 2", "Bend $1 enter 0,0,0 50,0,0 90", "");
  C("Maelstrom", "Line 1,0,0 30,0,0", "Maelstrom $1 enter 0,0,0 5 20 90", "n=0 N=1");
  C("RemapCPlane", B, "RemapCPlane $1 enter 0,0,0", "v=6000");
  C("SoftMove", "Point 0,0,0; Point 1000,0,0", "SoftMove $* 0,0,0 50 0,0,10", "box=0,0,0,1000,0,10");
  C("Flow", "Point 5,1,0; Line 0,0,0 10,0,0; Line 0,0,0 0,10,0", "Flow $1 enter $2 $3 Yes", "n=1 box=-1,5,0,-1,5,0");
  C("Flow", "Line 2,1,0 8,1,0; Line 0,0,0 10,0,0; Arc 0,0,0 10,0,0 5,5,0", "Flow $1 enter $2 $3 Yes", "n=1");
  C("OrientOnCrv", "Point 0,0,0; Line 0,0,0 10,0,0", "OrientOnCrv $1 enter 0,0,0 $2 10,0,0", "box=10,0,0,10,0,0");
  C("OrientOnSrf", "Box -1,-1 1,1 2; Plane 10,10 50,50", "OrientOnSrf $1 enter 0,0,0 1,0,0 $2 30,30,0 enter", "v=8 box=29,29,0,31,31,2");
  C("OrientCrvToEdge", "Line 0,0,0 0,0,5; Plane 0,0 10,10", "OrientCrvToEdge $1 $2.e1 5,0,0 enter", "n=1 l=5");
  C("Symmetry", "Arc 0,0,0 10,0,0 5,3,0", "Symmetry $1 10,-5,0 10,5,0", "");
  C("Cage", "", "Cage 0,0,0 10,10,0 10", "n=1");
  C("CageEdit", B, "CageEdit $1 enter BoundingBox enter", "v=6000");
  C("ReleaseFromCage", B + "; CageEdit $1 enter BoundingBox enter", "ReleaseFromCage $1 enter", "same=$2");
  C("NamedPosition", B + "; NamedPosition Save one $1 enter; Move $1 enter 0,0,0 40,0,0", "NamedPosition Restore one", "box=0,0,0,10,20,30");
  C("RememberCopyOptions", "", "RememberCopyOptions No", "");
  C("BoxEdit", B, "BoxEdit $1 enter", "v=6000 box=0,0,0,10,20,30");
  C("Splop", "Sphere 0,0,0 2; Plane 10,10 60,60", "Splop $1 enter 0,0,0 2,0,0 $2 30,30,0 34,30,0", "n=1");
  C("SoftEditCrv", "Line 0,0,0 10,0,0", "SoftEditCrv $1 5,0,0 5,3,0", "");
  C("SoftEditSrf", "Plane 0,0 10,10", "SoftEditSrf $1 5,5,0 5,5,3", "");
  C("SoftTransform", "Point 0,0,0; Point 1000,0,0", "SoftTransform $* Move 0,0,0 50 0,0,10", "box=0,0,0,1000,0,10");
  C("ExtractOriginalCaptives", B + "; CageEdit $1 enter BoundingBox enter", "ExtractOriginalCaptives $1 enter", "n=1 v=6000");
}

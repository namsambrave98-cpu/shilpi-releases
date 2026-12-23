#include "audit.hpp"

void solidCases() {
  const std::string B = "Box 0,0 10,10 10";
  C("Box", "", "Box 0,0 10,20 30", "n=1 kind=solid v=6000 a=2200 faces=6 box=0,0,0,10,20,30");
  C("Box", "", "Box 0,0 10,20 -30", "v=6000 box=0,0,-30,10,20,0");
  C("Cylinder", "", "Cylinder 0,0,0 5 10", "n=1 kind=solid v=785.398 a=471.239 faces=3");
  C("Sphere", "", "Sphere 0,0,0 5", "n=1 kind=solid v=523.599 a=314.159 box=-5,-5,-5,5,5,5");
  C("Cone", "", "Cone 0,0,0 6 12", "n=1 kind=solid v=452.389 box=-6,-6,0,6,6,12");
  C("TruncatedCone", "", "TruncatedCone 0,0,0 10 5 10", "kind=solid v=1832.596 box=-10,-10,0,10,10,10");
  C("Torus", "", "Torus 0,0,0 10 2", "kind=solid v=789.568 box=-12,-12,-2,12,12,2");
  C("Pyramid", "", "Pyramid 0,0,0 10 4 15", "kind=solid v=1000 faces=5");
  C("TruncatedPyramid", "", "TruncatedPyramid 0,0,0 10 5 4 10", "kind=solid v=1166.667 faces=6");
  C("Tube", "", "Tube 0,0,0 10 8 20", "kind=solid v=2261.95 faces=4");
  C("Ellipsoid", "", "Ellipsoid 0,0,0 10 5 3", "kind=solid v=628.319 box=-10,-5,-3,10,5,3");
  C("Paraboloid", "", "Paraboloid 0,0,0 10 20 Yes", "kind=solid v=25132.7");
  C("Pipe", "Line 0,0,0 20,0,0", "Pipe $1 enter 2", "n=1 kind=solid v=251.327 box=0,-2,-2,20,2,2");
  C("Pipe", "Circle 0,0,0 20", "Pipe $1 enter 2", "n=1 kind=solid v=1579.14");
  C("ExtrudeCrv", "Rectangle 0,0 10,5", "ExtrudeCrv $1 enter 8 Yes", "n=1 kind=solid v=400 faces=6 box=0,0,0,10,5,8");
  C("ExtrudeCrv", "Circle 0,0,0 3", "ExtrudeCrv $1 enter 10 Yes", "kind=solid v=282.743 faces=3");
  C("ExtrudeCrv", "Circle 0,0,0 3", "ExtrudeCrv $1 enter 10 No", "kind=surface a=188.496");
  C("ExtrudeCrv", "Line 0,0,0 10,0,0", "ExtrudeCrv $1 enter -4 Yes", "a=40 box=0,0,-4,10,0,0");
  C("ExtrudeCrv", "Rectangle 0,0 10,10; Rectangle 2,2 8,8", "ExtrudeCrv $1 $2 enter 5 Yes", "n=1 kind=solid v=320 faces=10");  // nested: walls
  C("ExtrudeCrv", "Rectangle 0,0 10,10; Rectangle 2,2 8,8; Rectangle 3,3 7,7; Rectangle 20,0 30,10", "ExtrudeCrv $* 5 Yes", "n=3");
  C("ExtrudeCrv", "Rectangle 0,0 10,10; Rectangle 5,5 15,15", "ExtrudeCrv $1 $2 enter 5 Yes", "n=2");  // crossing outlines stay apart
  C("ExtrudeAlong", "Circle 0,0,0 3", "ExtrudeAlong $1 enter 0,0,0 0,5,10 Yes", "kind=solid v=282.743 box=-3,-3,0,3,8,10");
  C("Revolve", "Polyline 5,0,0 8,0,0 8,0,10 5,0,10 5,0,0 enter", "Revolve $1 enter 0,0,0 0,0,1 360", "kind=solid v=1225.22 box=-8,-8,0,8,8,10");
  C("Revolve", "Line 5,0,0 5,0,10", "Revolve $1 enter 0,0,0 0,0,1 90", "a=78.54 box=0,0,0,5,5,10");
  C("BooleanUnion", B + "; Box 5,5 15,15 10", "BooleanUnion $*", "N=1 kind=solid v=1750 faces=10");
  C("BooleanDifference", B + "; Box 5,5 15,15 10", "BooleanDifference $1 enter $2 enter Yes", "N=1 kind=solid v=750 faces=8");
  C("BooleanDifference", B + "; Cylinder 5,5,-2 2 14", "BooleanDifference $1 enter $2 enter No", "N=2 v=874.336 same=$2");
  C("BooleanIntersection", B + "; Box 5,5 15,15 10", "BooleanIntersection $1 $2", "kind=solid v=250 faces=6");
  C("BooleanSplit", B + "; Box 5,5 15,15 20", "BooleanSplit $1 enter $2 enter No", "N=3 v=1000 same=$2");
  C("Boolean2Objects", B + "; Box 5,5 15,15 10", "Boolean2Objects $1 $2 FirstMinusSecond", "v=750");
  C("Cap", "Circle 0,0,0 3; ExtrudeCrv $1 enter 10 No", "Cap $2 enter", "kind=solid v=282.743");
  C("CreateSolid", "Plane 0,0 10,10; Plane 0,0,10 10,10,10; Rectangle 0,0 10,10; ExtrudeCrv $3 enter 10 No", "CreateSolid $1 $2 $4 enter Yes", "kind=solid v=1000");
  C("FilletEdge", B, "FilletEdge $1 enter 1 all", "kind=solid v=975.587 faces=26");
  C("FilletEdge", B, "FilletEdge $1.e(0,0,5) enter 2 all", "kind=solid v=991.416 faces=7");
  C("ChamferEdge", B, "ChamferEdge $1 enter 1 all", "kind=solid v=946 faces=26");
  // Rhino's order: the number first, then the edges.
  C("FilletEdge", B, "FilletEdge 2 $1.e(0,0,5) enter", "kind=solid v=991.416 faces=7");
  C("ChamferEdge", B, "ChamferEdge 2 $1.e(0,0,5) enter", "kind=solid v=980 faces=7");
  C("ChamferEdge", B, "ChamferEdge $1.e(0,0,5) enter 2 all", "kind=solid v=980 faces=7");
  C("BlendEdge", B, "BlendEdge $1.e(0,0,5) enter 2", "kind=solid faces=7");
  C("Shell", B, "Shell $1.f(5,5,10) enter 1", "kind=solid v=424 faces=11");
  C("Shell", "Box 0,0 10,20 30", "Shell $1 enter 1", "v=1968");
  C("OffsetSrf", "Plane 0,0 10,10", "OffsetSrf $1 enter Solid=Yes 2", "kind=solid v=200");
  C("OffsetSrf", "Plane 0,0 10,10", "OffsetSrf $1 enter 2", "kind=surface a=100");
  C("OffsetSrf", "Plane 0,0 10,10", "OffsetSrf $1 enter Solid=Yes -3", "kind=solid v=300");
  C("MakeHole", B + "; Circle 5,5,10 2", "MakeHole $2 enter $1 0", "kind=solid v=874.336 faces=7");
  C("MakeHole", B + "; Circle 5,5,10 2", "MakeHole $2 enter $1 4", "kind=solid v=949.735");
  C("RoundHole", B, "RoundHole $1 5,5,10 2 0", "kind=solid v=874.336");
  C("RoundHole", B, "RoundHole $1 5,5,10 2 5", "v=937.168");
  C("PlaceHole", B + "; Circle 50,0,0 1", "PlaceHole $2 50,0,0 $1 5,5,10 0 0", "v=968.584");
  C("PlaceHole", B + "; Circle 50,0,0 1", "PlaceHole $2 50,0,0 $1 10,5,5 0 0", "v=968.584 faces=7");
  C("RevolvedHole", B + "; Polyline 30,0,0 32,0,0 32,0,4 30,0,4 30,0,0 enter", "RevolvedHole $2 30,0,0 30,0,4 $1 5,5,10", "v=949.735");
  const std::string H = B.substr(0) + "; RoundHole $1 3,3,10 1 0";
  C("MoveHole", H, "MoveHole $1.e(4,3,10) 3,3,10 6,6,10", "v=968.584 faces=7");
  C("CopyHole", H, "CopyHole $1.e(4,3,10) 3,3,10 7,7,10 enter", "v=937.168 faces=8");
  C("ArrayHole", H, "ArrayHole $1.e(4,3,10) 3 1 2.5 2.5", "v=905.752 faces=9");
  C("ArrayHolePolar", H, "ArrayHolePolar $1.e(4,3,10) 5,5,10 4 360", "v=874.336 faces=10");
  C("MirrorHole", H, "MirrorHole $1.e(4,3,10) 5,0,10 5,10,10", "v=937.168 faces=8");
  C("RotateHole", H, "RotateHole $1.e(4,3,10) 5,5,10 90", "v=968.584 faces=7");
  C("MoveFace", B, "MoveFace $1.f(5,5,10) 5", "kind=solid v=1500 box=0,0,0,10,10,15");
  C("MoveFace", B, "MoveFace $1.f(5,5,10) -5", "v=500");
  C("PushPull", B, "PushPull $1.f(10,5,5) 5", "kind=solid v=1500 faces=6 box=0,0,0,15,10,10");
  C("MoveEdge", B, "MoveEdge $1.e(10,5,10) 10,5,10 15,5,10", "kind=solid v=1250");
  C("MoveUntrimmedFace", B, "MoveUntrimmedFace $1.f(5,5,10) 0,0,0 0,0,3", "v=1300");
  C("MoveUntrimmedEdge", B, "MoveUntrimmedEdge $1.e(10,5,10) 10,5,10 15,5,10", "v=1250");
  C("FoldFace", B, "FoldFace $1.f(5,5,10) 0,0,10 0,10,10 15", "kind=solid");
  C("MergeAllCoplanarFaces", B + "; Line 5,-1,10 5,11,10; SplitFace $1.f(5,5,10) $2 enter", "MergeAllCoplanarFaces $1 enter", "faces=6 v=1000");
  C("WireCut", "Line 5,-5,10 5,15,10; Box 0,0 10,10 10", "WireCut $1 $2 enter CPlaneNormal Yes", "N=3 v=1000");
  C("SplitByPlane", B, "SplitByPlane $1 enter 5,0,0 5,10,0", "N=2 v=1000");
  C("Rib", "Line 2,5,5 8,5,5; Box 0,0 10,10 1", "Rib $1 2 $2 AcrossCurvePlane", "v=148");
  C("Boss", B + "; Circle 5,5,20 2", "Boss $2 enter $1 0 Yes", "v=1125.66");
  C("SphereTangentToThreeSurfaces", "Plane -20,-20 20,20; Box -21,-20 -20,20 20; Box -20,-21 20,-20 20", "SphereTangentToThreeSurfaces $1 $2.f(-20,0,5) $3.f(0,-20,5) enter 5 -15,-15,5", "n=1 box=-20,-20,0,-10,-10,10");
}

#include "audit.hpp"

void analyzeCases() {
  const std::string B = "Box 0,0 10,20 30";
  C("Distance", "", "Distance 0,0 3,4", "n=0 out~5");
  C("Length", "Line 0,0 10,0; Circle 0,0 5", "Length $1 $2 enter", "out~41.416");
  C("Area", B, "Area $1 enter", "out~2200");
  C("Area", "Circle 0,0 5", "Area $1 enter", "out~78.5");
  C("Volume", B, "Volume $1 enter", "out~6000");
  C("Volume", "Sphere 0,0,0 5", "Volume $1 enter", "out~523.599");
  C("Angle", "", "Angle 0,0 10,0 0,0 0,10", "out~90");
  C("Radius", "Circle 0,0 5", "Radius $1 5,0", "out~5");
  C("Diameter", "Circle 0,0 5", "Diameter $1 5,0", "out~10");
  C("AreaCentroid", "Rectangle 0,0 10,20", "AreaCentroid $1 enter", "out~5");
  C("VolumeCentroid", B, "VolumeCentroid $1 enter", "out~15");
  C("AreaMoments", B, "AreaMoments $1 enter", "out~2200");
  C("VolumeMoments", B, "VolumeMoments $1 enter", "out~6000");
  C("BoundingBox", "Sphere 0,0,0 5", "BoundingBox $1 enter", "n=1 v=1000 box=-5,-5,-5,5,5,5");
  C("Check", B, "Check $1 enter", "out~valid");
  C("What", B, "What $1 enter", "out~solid");
  C("List", B, "List $1 enter", "out~solid");
  C("EvaluatePt", "", "EvaluatePt 1,2,3", "out~1");
  C("ClosestPt", "Line 0,0 10,0", "ClosestPt $1 enter 5,7", "n=1 box=5,0,0,5,0,0");
  C("Curvature", "Circle 0,0 5", "Curvature $1 5,0", "out~5");
  C("Domain", "Line 0,0 10,0", "Domain $1", "out~10");
  C("Dir", "Line 0,0 10,0", "Dir $1 enter No", "");
  C("GCon", "Line 0,0 10,0; Line 10,0 20,0", "GCon $1 $2", "out~");
  C("CrvDeviation", "Line 0,0 10,0; Line 0,2 10,2", "CrvDeviation $1 $2", "out~2");
  C("PointDeviation", "Point 5,5,3; Plane 0,0 10,10", "PointDeviation $1 enter $2 enter", "out~3");
  C("PolygonCount", "MeshBox 0,0 10,10 10", "PolygonCount $1 enter", "out~");
  C("EdgeContinuity", B, "EdgeContinuity $1 enter", "");
  C("Clash", "Box 0,0 10,10 10; Box 5,5 15,15 10", "Clash $1 enter $2 enter 0 Yes", "out~");
  C("DraftAnglePoint", B, "DraftAnglePoint $1 10,5,5", "out~");
  C("ExtractBadSrf", B, "ExtractBadSrf $1 enter", "n=0");
  C("FaceNames", B, "FaceNames $1", "out~");
  C("Hydrostatics", "Box 0,0 1000,1000 1000", "Hydrostatics $1 enter 500 1025", "out~");
  C("SquishInfo", "Cylinder 0,0,0 5 10; ExtractSrf $1.f(5,0,5) enter; Squish $2", "SquishInfo $3", "out~");
  C("Calc", "", "Calc 2+3*4", "out~14");
  C("CalcRPN", "", "CalcRPN 2 3 +", "out~5");

  C("Block", "Line 0,0 10,0; Circle 5,5 2", "Block $1 $2 enter 0,0,0 Chair", "N=1 kind=block");
  C("Insert", "Line 0,0 10,0; Block $1 enter 0,0,0 A", "Insert A 20,20", "n=1 N=2 box=20,20,0,30,20,0");
  C("ExplodeBlock", "Line 0,0 10,0; Block $1 enter 0,0,0 A", "ExplodeBlock $1 enter", "N=1 l=10 kind=curve");
  C("Explode", "Line 0,0 10,0; Block $1 enter 0,0,0 A", "Explode $1 enter", "N=1 l=10 kind=curve");
  C("BlockEdit", "Line 0,0 10,0; Block $1 enter 0,0,0 A", "BlockEdit $1", "");
  C("BlockEditEnd", "Line 0,0 10,0; Block $1 enter 0,0,0 A; BlockEdit $1", "BlockEditEnd Save", "N=1 kind=block");
  C("RenameBlock", "Line 0,0 10,0; Block $1 enter 0,0,0 A", "RenameBlock A B", "");
  C("DeleteBlock", "Line 0,0 10,0; Block $1 enter 0,0,0 A", "DeleteBlock A", "N=0");
  C("ReplaceBlock", "Line 0,0 10,0; Block $1 enter 0,0,0 A; Circle 0,0 3; Block $2 enter 0,0,0 B", "ReplaceBlock $1 enter B", "l=18.85");
  C("AddObjectsToBlock", "Line 0,0 10,0; Block $1 enter 0,0,0 A; Line 0,5 10,5", "AddObjectsToBlock $1 $2 enter", "N=1 l=20");
  C("CreateUniqueBlock", "Line 0,0 10,0; Block $1 enter 0,0,0 A; Insert A 0,5", "CreateUniqueBlock $2 enter", "");
  C("BlockResetScale", "Line 0,0 10,0; Block $1 enter 0,0,0 A; Scale $1 enter 0,0,0 3", "BlockResetScale $1 enter", "l=10");

  C("Make2D", B, "Make2D $1 enter", "");
  C("Section", B, "Section $1 enter -5,10,0 15,10,0", "l=80");
  C("SectionZ", B, "SectionZ $1 enter 15", "l=60");
  C("FlatProfile", "Box 0,0 100,50 10", "FlatProfile $1 enter", "n=1 l=300");
  C("Sheet", B, "Sheet A3 Standard First", "");
  C("TitleBlock", "", "TitleBlock Title Cabinet", "");
  C("DeleteSheet", B + "; Sheet A3 Standard First", "DeleteSheet 1", "");

  C("Wall", "", "Wall 0,0 1000,0 enter 230 3000", "n=1 kind=solid v=690000000");
  C("Wall", "", "Wall 0,0 1000,0 1000,1000 enter 100 1000", "n=1 kind=solid v=200000000");
  C("Wall", "", "Wall 0,0 6000,0 6000,4000 0,4000 0,0 enter 230 3000", "n=1 kind=solid v=13800000000 faces=10");  // a closed room has no notch
  C("Wall", "", "Wall 8000,0 12000,0 14000,3000 enter 230 3000", "n=1 v=5247830380");                       // mitred at any angle
  C("Slab", "Rectangle 0,0 1000,1000", "Slab $1 150", "kind=solid v=150000000");
  C("Column", "", "Column 0,0 300 300 3000", "kind=solid v=270000000");
  C("AddLevel", "", "AddLevel First 3000", "");
  C("CurrentLevel", "AddLevel First 3000", "CurrentLevel First", "");
  C("Level", "Line 0,0 1,0; AddLevel First 3000", "Level $1 enter First", "");
  C("IfcClass", B, "IfcClass $1 enter IfcWall", "");
  C("Material", B, "Material $1 enter Teak", "");
  C("Schedule", "Wall 0,0 1000,0 enter 230 3000", "Schedule", "out~");
}

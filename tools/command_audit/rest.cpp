// Commands that need a set-up of their own: layouts and details, clipping planes, hatches, parts
// of meshes and SubD, hidden and locked objects, materials, pictures and files.
#include "audit.hpp"

#include <akriti/commands.hpp>
#include <akriti/document.hpp>
#include <akriti/io.hpp>

#include <cstdio>
#include <fstream>

using namespace ak;

namespace {
void writeBmp(const char* path) {  // 4 x 4, black to white
  const unsigned char head[54] = {'B', 'M', 102, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, 4, 0, 0, 0, 4, 0, 0, 0, 1, 0, 24, 0};
  std::ofstream f(path, std::ios::binary);
  f.write(reinterpret_cast<const char*>(head), 54);
  for (int y = 0; y < 4; ++y)
    for (int x = 0; x < 4; ++x)
      for (int c = 0; c < 3; ++c) f.put(char((x + y) * 40));
}
}  // namespace

void restCases() {
  writeBmp("/tmp/audit-pic.bmp");
  std::ofstream("/tmp/audit-pat.pat") << "*LINES45, diagonal lines\n45, 0,0, 0,3\n";
  try {
    Document d;
    CommandSession::runLine(d, "Box 0,0,0 10,10 10", Plane::worldXY(), {});
    io::exportFile(d, "/tmp/audit-a.3dm"), io::exportFile(d, "/tmp/audit-a.step"), io::exportFile(d, "/tmp/audit-a.igs");
  } catch (const std::exception& e) { printf("rest: set-up files: %s\n", e.what()); }

  // Files
  C("Audit3dmFile", "", "Audit3dmFile /tmp/audit-a.3dm", "");
  C("IGESStudy", "", "IGESStudy /tmp/audit-a.igs", "");
  C("STEPTree", "", "STEPTree /tmp/audit-a.step", "");
  C("StepUnitsAndTolerance", "", "StepUnitsAndTolerance /tmp/audit-a.step", "");
  C("ImportAnnotationStyles", "", "ImportAnnotationStyles /tmp/audit-a.3dm", "");
  C("ImportHatchPatterns", "", "ImportHatchPatterns /tmp/audit-pat.pat Millimetres", "out~1_pattern_added");
  C("ReadViewportsFromFile", "", "ReadViewportsFromFile /tmp/audit-a.3dm", "");
  C("Worksession", "", "Worksession Attach /tmp/audit-a.3dm", "n=1 v=1000");
  C("LimitReferenceModel", "Worksession Attach /tmp/audit-a.3dm", "LimitReferenceModel Box -1,-1,-1 11,11,11", "");
  C("CopyLinkedBlockDefinition", "Insert /tmp/audit-a.3dm LinkFile=Yes 0,0,0", "CopyLinkedBlockDefinition audit-a copy1", "");
  C("ExportLinkedBlocks", "Insert /tmp/audit-a.3dm LinkFile=Yes 0,0,0", "ExportLinkedBlocks /tmp", "");
  C("SelBlockInstanceNamed", "Box 0,0 1,1 1; Block $1 enter 0,0,0 chair", "SelBlockInstanceNamed chair", "sel=$2");

  // Pictures and heights
  C("Picture", "", "Picture /tmp/audit-pic.bmp 0,0 20,0", "n=1");
  C("Heightfield", "", "Heightfield /tmp/audit-pic.bmp 0,0 100 100 20 4", "n=1");

  // Materials, textures, lights
  const std::string mat = "Box 0,0 10,10 10; NewMaterial Paint red";
  C("SetMaterial", mat, "SetMaterial red Roughness 0.3", "");
  C("SetMaterialTexture", mat, "SetMaterialTexture red Color Wood 100 0", "");
  C("DeleteMaterial", mat, "DeleteMaterial red", "");
  C("ExportMaterial", mat, "ExportMaterial red /tmp/audit-red.akmat", "");
  C("ImportMaterial", "Box 0,0 10,10 10; NewMaterial Paint red; ExportMaterial red /tmp/audit-red2.akmat; DeleteMaterial red",
    "ImportMaterial /tmp/audit-red2.akmat", "out~red");
  C("AssignTexture", "Box 0,0 10,10 10", "AssignTexture $1 enter /tmp/audit-pic.bmp 100", "");
  C("LightProperties", "PointLight 0,0,10", "LightProperties $1 enter", "");
  C("EditLightByHighlight", "Box 0,0 10,10 10; PointLight 30,30,30", "EditLightByHighlight $2 $1 5,5,10", "");
  C("SetViewFocusDistance", "Box 0,0 10,10 10", "SetViewFocusDistance 0,0,0 5", "err");
  C("SelRenderColor", "Box 0,0 10,10 10; NewMaterial Paint red; AssignMaterial $1 enter red", "SelRenderColor #cc8844", "");

  // Drafting
  const std::string dim = "Dim 0,0 10,0 5,5";
  C("DimRecenterText", dim, "DimRecenterText $1 enter", "");
  C("AnnotationOverride", dim, "AnnotationOverride $1 enter TextHeight 8", "");
  C("SetAnnotationStyle", dim, "SetAnnotationStyle Default TextHeight 8", "");
  C("DeleteAnnotationStyle", "NewAnnotationStyle \"Millimetres 1:10\"", "DeleteAnnotationStyle Millimetres", "");
  C("ConvertDots", "Dot hi 0,0,0", "ConvertDots $1 enter", "kind=point");
  C("Linetype", "", "Linetype dashes 5,2", "");
  C("SetCustomLinetype", "Line 0,0 10,0", "SetCustomLinetype $1 enter 5,2,0,2", "");
  C("ExtractLineTypeSegments", "Line 0,0 100,0; SetCustomLinetype $1 enter 5,5", "ExtractLineTypeSegments $1 enter", "n=10 l=50");
  C("SetLayerSectionStyle", "-Layer New walls", "SetLayerSectionStyle walls Hatch1 1 45 Viewport 3", "");
  const std::string hat = "Rectangle 0,0 10,10; Hatch $1 enter";
  C("HatchBase", hat, "HatchBase $2 enter 1,1", "");
  C("HatchBoundary", hat, "HatchBoundary $2 enter", "n=1 l=40");
  C("HatchEdit", hat, "HatchEdit $2 enter", "");
  C("HatchRotation", hat, "HatchRotation $2 enter 30", "");
  C("HatchScale", hat, "HatchScale $2 enter 2", "");
  C("ExtractPipedCurve", "Line 0,0 50,0; Pipe $1 enter 3", "ExtractPipedCurve $2 enter", "n=1 l=50");

  // Hidden, locked, history, guides
  const std::string two = "Box 0,0 1,1 1; Box 5,0 6,1 1";
  C("ShowSelected", two + "; Hide $1 $2 enter", "ShowSelected $1 enter", "");
  C("UnlockSelected", two + "; Lock $1 $2 enter", "UnlockSelected $1 enter", "");
  C("UndoSelected", "Box 0,0 1,1 1; Move $1 enter 0,0,0 10,0,0", "UndoSelected $1 enter", "box=0,0,0,1,1,1");
  C("HistoryPurge", "History Yes Yes; Line 0,0 10,0; ExtrudeCrv $1 enter 5 Yes", "HistoryPurge $2 enter", "");
  C("RemoveGuide", "AddGuide 0,0 10,0", "RemoveGuide 5,0", "");
  C("CPlaneObject", "Rectangle 0,0 10,10", "CPlaneObject $1", "");

  // Layouts and details
  const std::string lay = "Box 0,0 100,50 30; -Layout P1 A3 Landscape 1 ThirdAngle; SetLayout P1";
  C("-LayoutProperties", lay, "-LayoutProperties P1 A2 Landscape", "");
  C("MoveLayout", "-Layout P1 A3 Landscape 0 ThirdAngle; -Layout P2 A3 Landscape 0 ThirdAngle", "MoveLayout P2 -1", "");
  C("SetLayout", "-Layout P1 A3 Landscape 0 ThirdAngle", "SetLayout P1", "");
  C("Detail", "Box 0,0 100,50 30; -Layout P1 A3 Landscape 0 ThirdAngle; SetLayout P1", "Detail 20,20 200,150 Top", "n=1");
  C("DetailDisplay", lay, "DetailDisplay $L enter Shaded", "");
  C("DetailLock", lay, "DetailLock $L enter", "");
  C("DetailUnlock", lay + "; DetailLock $L enter", "DetailUnlock $L enter", "");
  C("DetailProjection", lay, "DetailProjection $L enter Front", "");
  C("DetailScale", lay, "DetailScale $L enter 1 10", "");
  C("DetailDrawingScale", lay, "DetailDrawingScale $L enter 1:25", "");
  C("FromDetail", "Box 0,0 100,50 30; -Layout P1 A3 Landscape 0 ThirdAngle; Detail 150,120 260,200 Front", "FromDetail $L 330,160 ThirdAngle", "n=1");
  C("AddTitleBlock", lay, "AddTitleBlock -", "");
  C("LayoutUserText", lay, "LayoutUserText - Title Plan", "");
  C("ExportLayoutUserText", lay + "; LayoutUserText - Title Plan", "ExportLayoutUserText /tmp/audit-words.csv", "");
  C("ImportLayoutUserText", lay + "; LayoutUserText - Title Plan; ExportLayoutUserText /tmp/audit-words.csv", "ImportLayoutUserText /tmp/audit-words.csv", "");
  C("ZoomDetail", lay, "ZoomDetail $L enter", "");
  C("EnterDetail", lay, "EnterDetail $L", "");
  const std::string in = lay + "; EnterDetail $L";
  C("ChangeSpace", lay + "; Line 30,30 60,60", "ChangeSpace $L enter $3", "");
  C("HideInDetail", in, "HideInDetail $1 enter", "");
  C("HideInOtherDetails", in, "HideInOtherDetails $1 enter", "");
  C("ShowInDetail", in + "; HideInDetail $1 enter", "ShowInDetail", "");
  C("ShowSelectedInDetail", in + "; HideInDetail $1 enter", "ShowSelectedInDetail $1 enter", "");
  C("HideLayersInDetail", in, "HideLayersInDetail $1 enter", "");
  C("ShowLayersInDetail", in + "; HideLayersInDetail $1 enter", "ShowLayersInDetail *", "");

  // Clipping planes
  const std::string cp = "Box 0,0 20,20 20; ClippingPlane -5,-5,10 25,25,10";
  C("ClippingPlane", "Box 0,0 20,20 20", "ClippingPlane -5,-5,10 25,25,10", "n=1");
  C("ClippingPlaneProperties", cp, "ClippingPlaneProperties $2 enter", "");
  C("ClippingPlaneLayers", cp, "ClippingPlaneLayers $2 enter Exclude Default", "");
  C("ClippingPlaneObjects", cp, "ClippingPlaneObjects $2 enter $1 enter", "");
  C("DisableClippingPlane", cp, "DisableClippingPlane $2 enter", "");
  C("EnableClippingPlane", cp + "; DisableClippingPlane $2 enter", "EnableClippingPlane $2 enter", "");
  C("ClippingSections", cp, "ClippingSections", "");
  C("ExtractClippingSections", cp, "ExtractClippingSections $2 enter enter", "n=1 l=80");
  C("ExtractClippingSlices", cp, "ExtractClippingSlices $2 enter enter", "");
  C("ExportClippingSectionInfo", cp, "ExportClippingSectionInfo /tmp/audit-sect.csv", "");
  C("ClippingDrawings", cp, "ClippingDrawings $2 enter 50,0,0", "");
  C("EditClippingDrawings", cp + "; ClippingDrawings $2 enter 50,0,0", "EditClippingDrawings $L enter No Yes", "");
  C("ExportClippingDrawings", cp + "; ClippingDrawings $2 enter 50,0,0", "ExportClippingDrawings /tmp/audit-clip.dxf", "");

  // Parts of meshes
  const std::string tri = "3DFace 0,0 10,0 10,10 enter; 3DFace 0,0 10,10 0,10 enter; Join $1 $2 enter";
  const std::string box = "Mesh $1 enter";
  const std::string mb = "Box 0,0 10,10 10; Mesh $1 enter";
  C("CollapseMeshEdge", mb, "CollapseMeshEdge $2.e1 enter", "");
  C("CollapseMeshVertex", mb, "CollapseMeshVertex $2.v1", "");
  C("DupMeshEdge", mb, "DupMeshEdge $2.e1 enter", "n=1");
  C("DupMeshHoleBoundary", "3DFace 0,0 10,0 10,10 0,10", "DupMeshHoleBoundary $1.e1 enter", "n=1 l=40");
  C("FillMeshHole", mb + "; DeleteMeshFaces $2.f1 enter", "FillMeshHole $2.e6 enter", "");
  C("ExtractConnectedMeshFaces", mb, "ExtractConnectedMeshFaces $2.f1 enter 10", "n=1 a=600");
  C("SelConnectedMeshFaces", mb, "SelConnectedMeshFaces $2.f1 enter 10", "");
  C("ExtractMeshPart", mb, "ExtractMeshPart $2.f1 enter", "");
  C("SelMeshPart", mb, "SelMeshPart $2.f1 enter", "");
  C("Merge2MeshFaces", tri, "Merge2MeshFaces $L.f1 $L.f2 enter", "");
  C("SwapMeshEdge", tri, "SwapMeshEdge $L.e3", "");
  C("SplitMeshEdge", tri, "SplitMeshEdge $L.e3 5,5,0", "");
  C("PatchSingleFace", "3DFace 0,0 10,0 10,10 enter; Point 0,10", "PatchSingleFace $1.v1 $1.v2 $1.v3 enter", "");
  C("UnweldEdge", mb, "UnweldEdge $2.e1 enter", "");
  C("UnweldVertex", mb, "UnweldVertex $2.v1 enter", "");
  C("WeldEdge", mb + "; UnweldEdge $2.e1 enter", "WeldEdge $2.e1 enter", "");
  C("WeldVertices", mb, "WeldVertices $2.v1 $2.v2 enter", "");
  C("AlignVertices", "3DFace 0,0 10,0 10,10 0,10; 3DFace 10.05,0 20,0 20,10 10.05,10", "AlignVertices $1 $2 enter 0.1", "");
  C("SplitMeshWithCurve", "MeshPlane 0,0 10,10; Line 5,-5 5,15", "SplitMeshWithCurve $1 enter $2 enter", "a=100");
  C("ApplyMesh", "Plane 0,0 10,10; Mesh $1 enter; Plane 20,0 40,20", "ApplyMesh $2 $3", "");
  C("ExtractUVMesh", "Plane 0,0 10,10; Mesh $1 enter", "ExtractUVMesh $2 enter", "");

  // Point clouds
  const std::string cloud = "Point 0,0,0; Point 10,0,0; Point 10,10,0; Point 0,10,0; PointCloud $* ";
  C("ReducePointCloud", cloud, "ReducePointCloud $L enter 2", "");
  C("PointCloudSection", cloud, "PointCloudSection $L enter 0,0 10,0", "");
  C("PointCloudContour", cloud, "PointCloudContour $L enter 0,0,0 1,0,0 5", "");

  // Parts of SubD objects
  const std::string sd = "SubDBox 0,0 10,10 10";
  C("SelEdgeLoop", sd, "SelEdgeLoop $1.e(5,0,10) enter", "");
  C("SelEdgeRing", sd, "SelEdgeRing $1.e(5,0,10) enter", "");
  C("SelFaceLoop", sd, "SelFaceLoop $1.e(5,0,10) enter", "");
  C("SelFacesToBoundary", sd, "SelFacesToBoundary $1.e(5,0,10) $1.e(10,5,10) $1.e(5,10,10) $1.e(0,5,10) enter", "");
  C("SelSubDEdges", sd, "SelSubDEdges $1 enter Which=Smooth", "");
  C("Slide", sd, "Slide $1.e(5,0,10) enter 0.25", "");
  C("SubDExpandEdges", sd, "SubDExpandEdges $1.e(5,0,10) enter 2", "");
  C("SubDSpinEdge", sd, "SubDSpinEdge $1.e(5,0,10) enter", "");
  C("Stitch", "SubDPlane 0,0 10,10", "Stitch $1.e(0,1,0) enter $1.e(10,1,0) enter", "");
  C("RadiateFind", sd, "RadiateFind $1.f(5,5,10) $1.f(5,0,5) enter", "");

  // Surfaces and textures that need something done to them first
  const std::string split = "Box 0,0 10,10 10; Line 5,-5,10 5,15,10; SplitFace $1.f(5,5,10) $2 enter";
  C("MergeFaces", split, "MergeFaces $1.f(2,5,10) $1.f(8,5,10) enter", "faces=6");
  C("MergeCoplanarFace", split, "MergeCoplanarFace $1.f(2,5,10) $1.f(8,5,10) enter", "faces=6");
  C("SetSurfaceTangent", "Line 0,0 10,0; Line 0,5 10,5; Line 0,10 10,10; Loft $1 $2 $3 enter", "SetSurfaceTangent $4.e(5,0,0) 5,0,0 5,-3,3", "");
  C("SplitRefitSurface", "Plane 0,0 10,10; Line 5,-5 5,15", "SplitRefitSurface $1 $2 enter", "a=100");
  C("Bake", "Box 0,0 10,10 10; NewMaterial Paint red; AssignMaterial $1 enter red; SetMaterialTexture red Color Wood 100 0", "Bake $1 enter 512", "");
  C("BakeMapping", "Box 0,0 10,10 10; Sphere 30,0,0 8; ApplyCustomMapping $1 enter $2 1", "BakeMapping $1 enter 1", "");
  C("ExtractCustomMappingObject", "Box 0,0 10,10 10; Sphere 30,0,0 8; ApplyCustomMapping $1 enter $2 1", "ExtractCustomMappingObject $1 1", "n=1");
  C("Radiate", "SubDBox -5,-5 5,5 10", "Radiate $1 enter 0,0,0 5,5,0 4", "");
}

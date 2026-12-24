// The last of the commands: picking by kind, mesh clean-ups by size and angle, and settings.
#include "audit.hpp"

#include <string>

void rest2Cases() {
  // Picking by kind: exactly the right objects, and nothing else.
  C("SelDimLinear", "Dim 0,0 10,0 5,5; Line 0,0 1,1", "SelDimLinear", "sel=$1");
  C("SelDimRadial", "Circle 0,0 5; DimRadius $1 9,9", "SelDimRadial", "sel=$2");
  C("SelDimAngular", "Line 0,0 10,0; Line 0,0 0,10; DimAngle $1 $2 5,5", "SelDimAngular", "sel=$3");
  C("SelDimOrdinate", "DimOrdinate 5,5 5,15; Line 0,0 1,1", "SelDimOrdinate", "sel=$1");
  C("SelDimCentermark", "Circle 0,0 5; Centermark $1 enter", "SelDimCentermark", "sel=$2");
  C("SelLeader", "Leader 0,0 5,5 enter hi; Line 0,0 1,1", "SelLeader", "sel=$1");
  C("SelDot", "Dot hi 0,0; Line 0,0 1,1", "SelDot", "sel=$1");
  C("SelDimOverride", "Dim 0,0 10,0 5,5; Dim 0,0 20,0 5,9; AnnotationOverride $1 enter TextHeight 8", "SelDimOverride", "sel=$1");
  C("SelDimTextOverride", "Dim 0,0 10,0 5,5", "SelDimTextOverride", "sel=none");
  C("SelAnnotationStyle", "Dim 0,0 10,0 5,5; Line 0,0 1,1", "SelAnnotationStyle Default", "sel=$1");
  C("SelTable", "Table 0,10 A|B; Line 0,0 1,1", "SelTable", "sel=$1");
  C("SelFontUse", "Text 0,0 hi; Line 0,0 1,1", "SelFontUse Arial", "sel=$1");
  C("SelLight", "PointLight 0,0,10; Line 0,0 1,1", "SelLight", "sel=$1");
  C("SelClippingPlane", "ClippingPlane 0,0 10,10; Line 0,0 1,1", "SelClippingPlane", "sel=$1");
  C("SelClippingPlaneInViewport", "ClippingPlane 0,0 10,10; Line 0,0 1,1", "SelClippingPlaneInViewport", "sel=$1");
  C("SelPicture", "Picture /tmp/audit-pic.bmp 0,0 20,0; Line 0,0 1,1", "SelPicture", "sel=$1");
  C("SelPtCloud", "Point 0,0; Point 1,1; PointCloud $1 $2 enter; Line 0,0 1,1", "SelPtCloud", "sel=$3");
  C("SelExtrusion", "Rectangle 0,0 10,10; ExtrudeCrv $1 enter 5 Yes; Box 20,0 30,10 5", "SelExtrusion", "");
  C("SelSubD", "SubDBox 0,0 10,10 10; Box 20,0 30,10 10", "SelSubD", "sel=$1");
  C("SelClosedSubD", "SubDBox 0,0 10,10 10; SubDPlane 20,0 30,10", "SelClosedSubD", "sel=$1");
  C("SelOpenSubD", "SubDBox 0,0 10,10 10; SubDPlane 20,0 30,10", "SelOpenSubD", "sel=$2");
  C("SelSubDFriendlyCrv", "InterpCrv 0,0 5,5 10,0 enter", "SelSubDFriendlyCrv", "");
  C("SelTrimmedSrf", "Plane 0,0 10,10; Circle 20,0 5; PlanarSrf $2 enter", "SelTrimmedSrf", "sel=$3");
  C("SelUntrimmedSrf", "Plane 0,0 10,10; Circle 20,0 5; PlanarSrf $2 enter", "SelUntrimmedSrf", "sel=$1");
  C("SelOpenPolysrf", "Box 0,0 10,10 10; Rectangle 20,0 30,10; ExtrudeCrv $2 enter 5 No", "SelOpenPolysrf", "sel=$3");
  C("SelNonManifold", "Box 0,0 10,10 10", "SelNonManifold", "sel=none");
  C("SelSelfIntersectingCrv", "Polyline 0,0 10,10 10,0 0,10 enter; Line 0,0 1,1", "SelSelfIntersectingCrv", "sel=$1");
  C("SelPrev", "Line 0,0 1,1; Line 0,0 2,2; SelAll; SelNone", "SelPrev", "sel=$1,$2");
  C("SelChildren", "History Yes Yes; Line 0,0 10,0; ExtrudeCrv $1 enter 5 Yes", "SelChildren", "");
  C("SelParents", "History Yes Yes; Line 0,0 10,0; ExtrudeCrv $1 enter 5 Yes", "SelParents", "");
  C("SelObjectsWithHistory", "History Yes Yes; Line 0,0 10,0; ExtrudeCrv $1 enter 5 Yes", "SelObjectsWithHistory", "sel=$2");
  C("History", "", "History No", "");
  C("SelControls", "Line 0,0 1,1", "SelControls", "");
  C("SelCaptives", "Line 0,0 1,1", "SelCaptives $1 enter", "");
  C("SelMirroredBlocks", "Line 0,0 1,0; Block $1 enter 0,0 a; Mirror $1 enter 5,0 5,10", "SelMirroredBlocks", "sel=$2");
  C("SelLayerNumber", "Line 0,0 1,1", "SelLayerNumber 0", "sel=$1");
  C("SelMaterialName", "Box 0,0 1,1 1; NewMaterial Paint red; AssignMaterial $1 enter red; Line 0,0 1,1", "SelMaterialName red", "sel=$1");
  const std::string mesh = "MeshPlane 0,0 10,10";
  C("SelMeshEdges", mesh, "SelMeshEdges $1 enter", "");
  C("SelNakedMeshEdgePt", mesh, "SelNakedMeshEdgePt $1 enter", "");
  C("SelMeshFacesByArea", mesh, "SelMeshFacesByArea $1 enter 0 1000", "");
  C("SelMeshFacesByAspectRatio", mesh, "SelMeshFacesByAspectRatio $1 enter 1 0", "");
  C("SelMeshFacesByDraftAngle", mesh, "SelMeshFacesByDraftAngle $1 enter 0 90", "");
  C("SelMeshFacesByEdgeLength", mesh, "SelMeshFacesByEdgeLength $1 enter 0 100", "");

  // Meshes
  C("AddNgonsToMesh", mesh, "AddNgonsToMesh $1 enter", "a=100");
  C("DeleteMeshNgons", mesh + "; AddNgonsToMesh $1 enter", "DeleteMeshNgons $1 enter", "a=100");
  C("CollapseMeshFacesByArea", mesh, "CollapseMeshFacesByArea $1 enter 0 0.001", "");
  C("CollapseMeshFacesByAspectRatio", mesh, "CollapseMeshFacesByAspectRatio $1 enter 50 0", "");
  C("CollapseMeshFacesByEdgeLength", mesh, "CollapseMeshFacesByEdgeLength $1 enter 0 0.001", "");
  const std::string mixed = "MeshPlane 0,0 10,10; 3DFace 20,0 30,0 30,10 20,10; Join $1 $2 enter";  // one face of 100 among small ones
  C("ExtractMeshFacesByArea", mixed, "ExtractMeshFacesByArea $L enter 50 200", "n=1 a=200");
  C("ExtractMeshFacesByAspectRatio", mesh, "ExtractMeshFacesByAspectRatio $1 enter 50 0", "n=0");
  C("ExtractMeshFacesByDraftAngle", "Box 0,0 10,10 10; Mesh $1 enter", "ExtractMeshFacesByDraftAngle $2 enter 80 90", "");
  C("ExtractMeshFacesByEdgeLength", mesh, "ExtractMeshFacesByEdgeLength $1 enter 50 100", "n=0");
  C("ExtractDuplicateMeshFaces", mesh, "ExtractDuplicateMeshFaces $1 enter", "");
  C("ExtractNonManifoldMeshEdges", mesh, "ExtractNonManifoldMeshEdges $1 enter", "n=0");
  C("MeshSelfIntersect", mesh, "MeshSelfIntersect $1 enter", "n=0");
  C("MatchMeshEdge", "3DFace 0,0 10,0 10,10 0,10; 3DFace 10.005,0 20,0 20,10 10.005,10", "MatchMeshEdge $1 $2 enter", "");
  C("ComputeVertexColors", mesh, "ComputeVertexColors $1 enter", "a=100");
  C("RemovePerFaceColors", mesh + "; SetPerFaceColorByFacePack $1 enter", "RemovePerFaceColors $1 enter", "");
  C("SetPerFaceColorByFacePack", mesh, "SetPerFaceColorByFacePack $1 enter", "");
  C("TriangulateNonPlanarQuads", "3DFace 0,0,0 10,0,0 10,10,3 0,10,0", "TriangulateNonPlanarQuads $1 enter 0.01", "");
  C("PolylineOnMesh", mesh, "PolylineOnMesh $1 1,1 9,1 9,9 enter", "n=1 l=16");
  C("ApplyMeshUVN", mesh + "; Plane 20,0 40,20", "ApplyMeshUVN $1 enter $2 1", "");
  C("SetMeshSurfaceParameters", mesh + "; Plane 0,0 10,10", "SetMeshSurfaceParameters $1 enter $2", "");
  C("AutomaticSubDFromMesh", "Box 0,0 10,10 10; Mesh $1 enter", "AutomaticSubDFromMesh $2 enter", "");

  // SubD
  C("InsertPoint", "SubDBox 0,0 10,10 10", "InsertPoint $1 5,0,10 5,10,10 enter", "");
  C("MakeSubDFriendly", "InterpCrv 0,0 5,5 10,0 15,3 enter", "MakeSubDFriendly $1 enter", "");
  C("SubDUnfriend", "InterpCrv 0,0 5,5 10,0 15,3 enter; MakeSubDFriendly $1 enter", "SubDUnfriend $1 enter", "");
  C("SubDDisplayToggle", "SubDBox 0,0 10,10 10", "SubDDisplayToggle $1 enter", "");
  C("Reflect", "SubDBox 2,0 10,10 10", "Reflect $1 enter 0,0 0,10 5,0", "box=-10,0,0,10,10,10");
  C("RemoveSymmetry", "SubDBox 2,0 10,10 10; Reflect $1 enter 0,0 0,10 5,0", "RemoveSymmetry $1 enter", "");

  // Surfaces, curves, analysis
  C("CreaseSplitting", "", "CreaseSplitting Yes", "");
  C("MakeUniformUV", "Plane 0,0 10,10", "MakeUniformUV $1 enter U", "a=100");
  C("RemoveMultiKnot", "InterpCrv 0,0 5,5 10,0 15,3 enter", "RemoveMultiKnot $1 enter", "");
  C("Bounce", "Line 10,-10 10,10; ExtrudeCrv $1 enter 5 No", "Bounce $2 enter 0,0,2 10,0,2 3", "");
  C("CutVolume", "Box 0,0,0 10,10 10; Box 5,-1,-1 12,11 12", "CutVolume $1 $2", "out~500");
  C("ThicknessAnalysis", "Box 0,0 10,10 10", "ThicknessAnalysis $1 enter 2 20", "");
  C("ThicknessAnalysisOff", "Box 0,0 10,10 10; ThicknessAnalysis $1 enter 2 20", "ThicknessAnalysisOff", "");

  // Drafting and layers
  const std::string two = "Rectangle 0,0 10,10; Rectangle 5,5 15,15";
  C("BringForward", two, "BringForward $1 enter", "");
  C("SendBackward", two, "SendBackward $2 enter", "");
  C("SendToBack", two, "SendToBack $2 enter", "");
  C("ClearDrawOrder", two + "; SendToBack $2 enter", "ClearDrawOrder $2 enter", "");
  C("DimRemoveOverrides", "Dim 0,0 10,0 5,5; AnnotationOverride $1 enter TextHeight 8", "DimRemoveOverrides $1 enter", "out~1");
  C("DupAnnotationStyle", "", "DupAnnotationStyle Default Big", "");
  C("NewAnnotationStyle", "", "NewAnnotationStyle \"Millimetres 1:10\"", "");
  C("SetCurrentAnnotationStyle", "", "SetCurrentAnnotationStyle Default", "");
  C("SetDimensionLayer", "-Layer New dims", "SetDimensionLayer dims", "");
  C("Hyperlink", "Line 0,0 1,1", "Hyperlink $1 enter example.org", "");
  C("SetLayerLinetype", "Line 0,0 1,1", "SetLayerLinetype $1 enter Dashed", "");
  C("SetLinetypeScale", "Line 0,0 1,1", "SetLinetypeScale 2", "");
  C("SetObjectLinetypeScale", "Line 0,0 1,1", "SetObjectLinetypeScale $1 enter 2", "");
  C("SetSectionStyle", "Box 0,0 1,1 1", "SetSectionStyle $1 enter Hatch1 1 45 Viewport 3", "");
  C("SectionStyleSource", "Box 0,0 1,1 1", "SectionStyleSource $1 enter ByLayer", "");
  C("AddGuide", "", "AddGuide 0,0 10,0", "");
  C("LayerBook", "-Layer New walls", "LayerBook Next", "");
  C("RedoMultiple", "Line 0,0 1,1; Line 0,0 2,2; Undo; Undo", "RedoMultiple 2", "N=2");
  C("SetObjectName", "Line 0,0 1,1", "SetObjectName $1 enter Rail", "");
  C("SetUserText", "Line 0,0 1,1", "SetUserText $1 enter room 12", "");
  C("UngroupAll", "Line 0,0 1,1; Line 0,0 2,2; Group $1 $2 enter", "UngroupAll $1 enter", "");

  // Blocks
  C("AddMissingBlockAttributeKeys", "Line 0,0 1,0; Block $1 enter 0,0 a", "AddMissingBlockAttributeKeys", "");
  C("ConvertTextToBlockAttribute", "Text 0,0 hi", "ConvertTextToBlockAttribute $1 enter Name -", "");
  C("PurgeRefObjects", "Line 0,0 1,0", "PurgeRefObjects", "");
  C("RescueBlockOrphans", "Line 0,0 1,0", "RescueBlockOrphans", "");
  C("UpdateLinkedBlocks", "Insert /tmp/audit-a.3dm LinkFile=Yes 0,0,0", "UpdateLinkedBlocks", "");

  // Views and visibility
  C("CPlane", "", "CPlane Front", "");
  C("CPlane3Pt", "", "CPlane3Pt 0,0,0 1,0,0 0,0,1", "");
  C("CPlaneElevation", "", "CPlaneElevation 10", "");
  C("CPlaneOrigin", "", "CPlaneOrigin 5,5,5", "");
  C("EnablePage", "", "EnablePage", "");
  C("ClearClippingSections", "ClippingPlane 0,0 10,10", "ClearClippingSections", "");
  C("SetObjectDisplayMode", "Box 0,0 1,1 1", "SetObjectDisplayMode $1 enter Ghosted", "");
  C("ClearAllObjectDisplayModes", "Box 0,0 1,1 1; SetObjectDisplayMode $1 enter Ghosted", "ClearAllObjectDisplayModes", "");
  C("HideSwap", "Line 0,0 1,1; Line 0,0 2,2; Hide $1 enter", "HideSwap", "out~1");
  C("LockSwap", "Line 0,0 1,1; Line 0,0 2,2; Lock $1 enter", "LockSwap", "");
  C("UnisolateLock", "Line 0,0 1,1; Line 0,0 2,2; IsolateLock $1 enter", "UnisolateLock", "");
  C("PerspectiveMatch", "", "PerspectiveMatch 0,0,0 0,0 10,0,0 1,0 10,10,0 1,1 0,10,0 0,1 0,0,10 0.5,0.5 10,0,10 0.7,0.5 enter", "");

  // Rendering and animation
  C("Materials", "NewMaterial Paint red", "Materials", "out~red");
  C("AssignBlankTexture", "Box 0,0 10,10 10", "AssignBlankTexture $1 enter 512 Blank", "");
  C("Environments", "", "Environments enter", "");
  C("GroundPlane", "", "GroundPlane On=Yes", "");
  C("Sun", "", "Sun On=Yes", "");
  C("RenderSettings", "", "RenderSettings enter", "");
  C("RefreshAllTextures", "", "RefreshAllTextures", "");
  C("RenderMergeIdenticalMaterials", "NewMaterial Paint red; NewMaterial Paint red2", "RenderMergeIdenticalMaterials", "");
  C("RenderReportImageFiles", "", "RenderReportImageFiles", "");
  C("RenderReportMissingImageFiles", "", "RenderReportMissingImageFiles", "");
  C("RenderAssignMaterialToLayer", "Box 0,0 1,1 1", "RenderAssignMaterialToLayer Default \"Teak wood\"", "");
  C("RenderAssignMaterialToLayersOfObjects", "Box 0,0 1,1 1", "RenderAssignMaterialToLayersOfObjects $1 enter \"Teak wood\"", "");
  C("SynchronizeRenderColors", "Box 0,0 1,1 1", "SynchronizeRenderColors $1 enter", "");
  C("SetTurntableAnimation", "", "SetTurntableAnimation 36", "");
  C("SetFlythroughAnimation", "Circle 0,0,10 50", "SetFlythroughAnimation $1 30", "");
  C("SetPathAnimation", "Circle 0,0,10 50; Circle 0,0 5", "SetPathAnimation $1 $2 30", "");
  C("SetOneDaySunAnimation", "", "SetOneDaySunAnimation 2026-06-21 7 19 60", "");
  C("SetSeasonalSunAnimation", "", "SetSeasonalSunAnimation 2026-01-01 2026-12-31 12 30", "");

  // Texture mapping
  const std::string bx = "Box 0,0 10,10 10";
  C("ApplyCustomMapping", bx + "; Sphere 30,0,0 8", "ApplyCustomMapping $1 enter $2 1", "");
  C("ApplyOcsMapping", bx, "ApplyOcsMapping $1 enter 0,0 1,0 0,1", "");
  C("EditMapping", bx + "; ApplyBoxMapping $1 enter Object", "EditMapping $1 enter 1 Size 5 5 5", "");
  C("MatchMapping", bx + "; Box 20,0 30,10 10; ApplyBoxMapping $1 enter Object", "MatchMapping $2 enter $1", "");
  C("RemoveMappingChannel", bx + "; ApplyBoxMapping $1 enter Object", "RemoveMappingChannel $1 enter 0", "");
  C("PackTextures", bx + "; Unwrap $1 enter enter", "PackTextures $1 enter 1", "");
  C("UnpackTextures", bx + "; Unwrap $1 enter enter; PackTextures $1 enter 1", "UnpackTextures $1 enter 1", "");

  // Files and model settings
  C("EarthAnchorPoint", "", "EarthAnchorPoint 0,0,0 11 76 0", "");
  C("ModelBasepoint", "", "ModelBasepoint 1,1", "");
  C("ExportBitmaps", "Box 0,0 1,1 1; AssignTexture $1 enter /tmp/audit-pic.bmp 10", "ExportBitmaps /tmp/audit-bitmaps", "");
  C("IgesImportOptions", "", "IgesImportOptions Yes No", "");
  C("ReadEveryIGESEntity", "", "ReadEveryIGESEntity Yes", "");
  C("SetIgesLayerLevelMap", "", "SetIgesLayerLevelMap Yes", "");
  C("Rescue3dmFile", "", "Rescue3dmFile /tmp/audit-a.3dm", "n=1");
  C("UseExtrusions", "", "UseExtrusions", "");
}

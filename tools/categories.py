# Sorting of Rhino's later-priority (P3) commands into working groups, and the commands that only make
# sense inside Rhino itself. Used by parity.py. Names only; nothing copied from McNeel's help text.
import re

NOT_APPLICABLE = {
    'About': "Rhino's own about box; Akriti has Help > About",
    'CheckInLicense': "returns a Rhino licence to McNeel's licence server",
    'CheckOutLicense': "borrows a Rhino licence from McNeel's licence server",
    'Login': "signs in to a McNeel (Rhino) account",
    'Logout': "signs out of a McNeel (Rhino) account",
    'PackageManager': "McNeel's online plug-in store for Rhino",
    'PlugInManager': "loads and unloads Rhino plug-ins (.rhp files), which only run inside Rhino",
    'MigratePlugins': "moves Rhino plug-ins between Rhino versions",
    'UpdatePlugins': "updates Rhino plug-ins from McNeel's servers",
    'Tutorials': "opens McNeel's Rhino tutorial website",
    'Notifications': "shows messages from McNeel's account service",
    'GetIssueState': "looks up a bug in McNeel's own issue tracker",
    'GrasshopperDeveloperSettings': "Grasshopper plug-in development settings for Rhino's Grasshopper",
    'GrasshopperFolders': "folders where Rhino's Grasshopper looks for its plug-ins",
    'GrasshopperGetSDKDocumentation': "downloads McNeel's Grasshopper SDK help",
    'GrasshopperIgnorePlugin': "skips a Grasshopper plug-in assembly when Rhino's Grasshopper starts",
    'GrasshopperLoadOneByOne': "asks about each Grasshopper plug-in assembly as Rhino's Grasshopper starts",
    'GrasshopperPluginList': "lists Grasshopper plug-in assemblies loaded into Rhino",
    'SetCurrentRenderPlugIn': "chooses which Rhino render plug-in renders; Akriti has one renderer",
    'SystemInfo': "Rhino's support report for McNeel; Akriti shows its version and graphics on start",
    'WebBrowser': "opens Rhino's built-in web browser panel",
    'Alerter': "Rhino's internal alert test command",
    'ResetMessageBoxes': "resets Rhino's \"don't show again\" boxes",
}

def category(n):
    if n in NOT_APPLICABLE: return 'not applicable'
    if re.match(r'^Dig[A-Z]|^Digitize$', n): return 'hardware (digitizer arms)'
    if re.match(r'^(SubD|ToSubD|ToNURBS|Crease|RemoveCrease|Bevel|Fill$|Inset|Slide|Symmetry|RemoveSymmetry|Reflect|'
                r'MakeSubDFriendly|PackSubDFaces|RepairSubD|ExtrudeSubD|OffsetSubD|AutomaticSubDFromMesh|InsertPoint|'
                r'DeleteFaces|SelEdgeLoop|SelEdgeRing|SelFaceLoop|SelFacesToBoundary|SelSubD|SelClosedSubD|SelOpenSubD|'
                r'CreaseSplitting|DivideAlongCreases|SnapToSubDObject|FoldFace|Stitch|AlignVertices|Bridge$|InsertEdge|MultiPipe)', n):
        return 'SubD'
    if re.search(r'Mesh|^(QuadRemesh|Weld|WeldVertices|WeldEdge|Unweld|UnweldVertex|UnweldEdge|SwapMeshEdge|PolygonCount|'
                 r'PointCloud|ReducePointCloud|SelPtCloud|AddNgonsToMesh|DeleteMeshNgons|ApplyMesh$|ApplyMeshUVN|'
                 r'CullDegenerateMeshFaces|FillMeshHoles?|ShrinkWrap|SplitDisjointMesh|Merge2MeshFaces|'
                 r'SelConnectedMeshFaces|SelNakedMeshEdgePt|QuadrangulateMesh|TriangulateNonPlanarQuads|'
                 r'ComputeVertexColors|RemovePerFaceColors|SetPerFaceColorByFacePack|ClearAllMeshes|SelNonManifold|'
                 r'NonmanifoldMerge|ZoomNonManifold|ExtractNonManifoldMeshEdges)', n):
        return 'meshes'
    if re.match(r'^(Render|Apply[A-Za-z]*Mapping|Bake|Environments|Lights|DirectionalLight|LinearLight|PointLight|'
                r'RectangularLight|Spotlight|SetSpotlightToView|SetViewToSpotlight|EditLightBy|Sun$|Materials|'
                r'DownloadLibraryTextures|PackTextures|UnpackTextures|RefreshAllTextures|UVEditor|Unwrap|MappingWidget|'
                r'Snapshots|Turntable|RecordAnimation|PlayAnimation|Set[A-Za-z]*Animation|View[A-Za-z]*Frame|'
                r'ViewFrameNumber|GroundPlane|Libraries|ContentFilter|ExtractRenderMesh|ShowRenderMesh|HideRenderMesh|'
                r'ToggleRenderMesh|TriangulateRenderMeshes|AssignBlankTexture|MatchMapping|ExtractUVMesh|'
                r'RemoveMappingChannel|SynchronizeRenderColors|SelLight|SelMaterialName|SelRenderColor|SelMappingWidget|'
                r'CloseRenderWindow|CopyRenderWindowToClipboard|SaveRenderWindowAs|BatchRenderNamedViews|'
                r'ExtractCustomMappingObject|ApplyCustomMapping|EarthAnchorPoint|ShowZBuffer)', n):
        return 'rendering'
    if re.match(r'^(Open|Save|SaveAs|SaveACopy|SaveAsTemplate|SaveSmall|Import|ImportAnnotationStyles|ImportLayout|Export|'
                r'New$|Options|OptionsExport|OptionsImport|OptionsPage|DocumentProperties|DocumentPropertiesPage|'
                r'DocumentText|Audit|Audit3dmFile|Rescue|Autosave|IncrementalSave|Purge|PurgeRefObjects|Worksession|'
                r'SetWorkingFolder|Notes|IGES|IgesImportOptions|ReadEveryIGESEntity|SetIgesLayerLevelMap|STEPTree|'
                r'StepUnitsAndTolerance|Revert|Print|ReadViewportsFromFile|ScriptEditor|RunScript|RunPythonScript|'
                r'EditPythonScript|EditScript|LoadScript|Macros|MacroEditor|ReadCommandFile|Echo|NoEcho|Run$|'
                r'ExportRuiFile|ExportWithOrigin|ExportBitmaps|ExportLinkedBlocks|LimitReferenceModel|Insert$|'
                r'FileExplorer|Exit|Check$|CheckNewObjects|SetDocumentUserText|GetDocumentUserText|Hyperlink|OpenURL|'
                r'AttachGHSData|ClearUndo|AcadSchemes|AddMissingBlockAttributeKeys|ExtractBadSrf|SelBadObjects|'
                r'ModelBasepoint|Units|Grasshopper$|GrasshopperPlayer)', n):
        return 'file and settings'
    if re.match(r'^(3View|4View|OneView|Zoom|Pan$|RotateView|RotateCamera|TiltView|Named(View|Position|Selections)|'
                r'SetView|SetViewFocusDistance|Show|Hide|Isolate|Unisolate|IsolateLock|UnisolateLock|Lock|Unlock|'
                r'LockSwap|HideSwap|Gumball|Osnap|DisableOsnap|ProjectOsnap|Snap|SnapSize|SnapToLocked|SnapToOccluded|'
                r'SnapToMeshes|SnapToMeshObject|Ortho|OrthoAngle|OrthoSnapToCPlaneZ|Grid|SmartTrack|Toolbar|Toggle|'
                r'Menus|CommandPrompt|DisplayCommandPrompt|CommandHistory|CommandList|Commands$|CommandHelp|Help$|'
                r'Fullscreen|Maximize|Minimize|MaxViewport|Viewport|NewViewport|NewFloatingViewport|CloseViewport|'
                r'NextViewport|PrevViewport|NextOrthoViewport|NextPerspectiveViewport|NextViewportToTop|'
                r'BringViewportToTop|PushViewportToBack|SetActiveViewport|SetMaximizedViewport|SplitViewport|'
                r'SwapView|SynchronizeViews|SynchronizeCPlanes|WindowLayout|SaveWindowLayout|Shade|ShadeSelected|'
                r'FlatShade|RefreshShade|SetDisplayMode|SetObjectDisplayMode|ClearAllObjectDisplayModes|'
                r'DisplayProperties|LinetypeDisplay|Isometric|Plan$|Camera|DollyZoom|PerspectiveAngle|'
                r'PerspectiveMatch|GradientView|WalkAbout|Zoom1To1Calibrate|SetRedrawOff|SetRedrawOn|'
                r'SetZoomExtentsBorder|ViewCaptureTo|ScreenCaptureTo|Echo|PopupMenu|PopupPopular|PopupToolbar|'
                r'HighlightObjectLayers|BackgroundBitmap|Picture|CurvatureAnalysisOff|ZebraOff|EMapOff|'
                r'DraftAngleAnalysisOff|ThicknessAnalysisOff|ShowEdgesOff|ShowDirOff|ShowEndsOff|PointsOff|'
                r'CurvatureGraphOff|UndoView|RedoView|LockViewport|ToolbarLock|ToolbarReset|MoveTargetToObjects|'
                r'CopyCPlaneSettingsToAll|CopyCPlaneToAll|DragMode|DragStrength|SelectionFilter|Lasso|Cancel|Enter|'
                r'EnterEnd|Pause|MultiPause|Repeat|Reset|Restore|DecimalPoint|SetOrtho|SetSnap|ViewportTabs|'
                r'ViewportProperties|SetLinetypeScale|ExtractWireframe)', n):
        return 'display and interface'
    return 'everyday work'

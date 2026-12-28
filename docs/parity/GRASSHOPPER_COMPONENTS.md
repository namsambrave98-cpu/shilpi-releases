# Grasshopper component parity

Build order for Design Studio's node editor. This lists the most used Grasshopper components by tab, by their public names, written from memory and still to be checked against McNeel's component reference. It is not the full set: Grasshopper ships well over a thousand components. Nothing here comes from Grasshopper's code, icons or help.

Grasshopper itself and its SDK only run inside an installed, licensed Rhino, so Design Studio has its own node engine with nodes that do the same jobs. Data trees work as in Grasshopper: branches with paths such as {0;2}, matched branch by branch, with the last branch repeating for shorter inputs. Load the example with the startup line "graph trees".

Totals: 241 components listed. has 53, partial 4, lacks 184.

| Tab | Priority | has | partial | lacks |
|---|---|---|---|---|
| Params | P2 | 5 | 0 | 15 |
| Maths | P2 | 4 | 0 | 25 |
| Sets | P1 | 15 | 0 | 16 |
| Vector | P2 | 1 | 1 | 22 |
| Curve | P1 | 7 | 0 | 32 |
| Surface | P1 | 18 | 1 | 30 |
| Mesh | P3 | 0 | 0 | 13 |
| Intersect | P2 | 0 | 0 | 9 |
| Transform | P2 | 2 | 2 | 14 |
| Display | P3 | 0 | 0 | 7 |
| Script | P3 | 1 | 0 | 1 |

| Tab | Component | Priority | Status | Design Studio |
|---|---|---|---|---|
| Params | Point | P2 | has | node Point |
| Params | Vector | P2 | lacks |  |
| Params | Curve | P2 | lacks |  |
| Params | Surface | P2 | lacks |  |
| Params | Brep | P2 | lacks |  |
| Params | Mesh | P2 | lacks |  |
| Params | Number | P2 | has | node Number |
| Params | Integer | P2 | lacks |  |
| Params | Boolean | P2 | lacks |  |
| Params | Text | P2 | has | node Text |
| Params | Colour | P2 | lacks |  |
| Params | Geometry | P2 | lacks |  |
| Params | Number Slider | P2 | has | node Number |
| Params | Panel | P2 | has | node Text |
| Params | Boolean Toggle | P2 | lacks |  |
| Params | Button | P2 | lacks |  |
| Params | Value List | P2 | lacks |  |
| Params | Gradient | P2 | lacks |  |
| Params | Graph Mapper | P2 | lacks |  |
| Params | Data Recorder | P2 | lacks |  |
| Maths | Addition | P2 | has | node Add |
| Maths | Subtraction | P2 | has | node Subtract |
| Maths | Multiplication | P2 | has | node Multiply |
| Maths | Division | P2 | has | node Divide |
| Maths | Negative | P2 | lacks |  |
| Maths | Absolute | P2 | lacks |  |
| Maths | Power | P2 | lacks |  |
| Maths | Square Root | P2 | lacks |  |
| Maths | Modulus | P2 | lacks |  |
| Maths | Sine | P2 | lacks |  |
| Maths | Cosine | P2 | lacks |  |
| Maths | Tangent | P2 | lacks |  |
| Maths | Radians | P2 | lacks |  |
| Maths | Degrees | P2 | lacks |  |
| Maths | Expression | P2 | lacks |  |
| Maths | Evaluate | P2 | lacks |  |
| Maths | Larger Than | P2 | lacks |  |
| Maths | Smaller Than | P2 | lacks |  |
| Maths | Equality | P2 | lacks |  |
| Maths | Mass Addition | P2 | lacks |  |
| Maths | Average | P2 | lacks |  |
| Maths | Bounds | P2 | lacks |  |
| Maths | Remap Numbers | P2 | lacks |  |
| Maths | Round | P2 | lacks |  |
| Maths | Random | P2 | lacks |  |
| Maths | Pi | P2 | lacks |  |
| Maths | Gate And | P2 | lacks |  |
| Maths | Gate Or | P2 | lacks |  |
| Maths | Gate Not | P2 | lacks |  |
| Sets | Series | P1 | has | node Series |
| Sets | Range | P1 | has | node Range |
| Sets | Fibonacci | P1 | lacks |  |
| Sets | List Item | P1 | has | node List Item |
| Sets | List Length | P1 | has | node List Length |
| Sets | Reverse List | P1 | has | node Reverse List |
| Sets | Sort List | P1 | has | node Sort List |
| Sets | Shift List | P1 | has | node Shift List |
| Sets | Cull Pattern | P1 | lacks |  |
| Sets | Cull Index | P1 | lacks |  |
| Sets | Dispatch | P1 | lacks |  |
| Sets | Weave | P1 | lacks |  |
| Sets | Merge | P1 | has | node Merge |
| Sets | Partition List | P1 | has | node Partition List |
| Sets | Sub List | P1 | lacks |  |
| Sets | Insert Items | P1 | lacks |  |
| Sets | Replace Items | P1 | lacks |  |
| Sets | Flatten Tree | P1 | has | node Flatten Tree |
| Sets | Graft Tree | P1 | has | node Graft Tree |
| Sets | Simplify Tree | P1 | has | node Simplify Tree |
| Sets | Flip Matrix | P1 | has | node Flip Matrix |
| Sets | Path Mapper | P1 | lacks |  |
| Sets | Tree Branch | P1 | has | node Tree Branch |
| Sets | Explode Tree | P1 | lacks |  |
| Sets | Entwine | P1 | has | node Entwine |
| Sets | Cross Reference | P1 | lacks |  |
| Sets | Duplicate Data | P1 | lacks |  |
| Sets | Repeat Data | P1 | lacks |  |
| Sets | Sequence | P1 | lacks |  |
| Sets | Create Set | P1 | lacks |  |
| Sets | Member Index | P1 | lacks |  |
| Vector | Construct Point | P2 | has | node Point |
| Vector | Deconstruct | P2 | lacks |  |
| Vector | Unit X | P2 | lacks |  |
| Vector | Unit Y | P2 | lacks |  |
| Vector | Unit Z | P2 | lacks |  |
| Vector | Vector 2Pt | P2 | partial | Vector (point plus offsets) |
| Vector | Amplitude | P2 | lacks |  |
| Vector | Vector Length | P2 | lacks |  |
| Vector | Cross Product | P2 | lacks |  |
| Vector | Dot Product | P2 | lacks |  |
| Vector | Distance | P2 | lacks |  |
| Vector | XY Plane | P2 | lacks |  |
| Vector | XZ Plane | P2 | lacks |  |
| Vector | YZ Plane | P2 | lacks |  |
| Vector | Construct Plane | P2 | lacks |  |
| Vector | Plane Normal | P2 | lacks |  |
| Vector | Deconstruct Plane | P2 | lacks |  |
| Vector | Square | P2 | lacks |  |
| Vector | Hexagonal | P2 | lacks |  |
| Vector | Rectangular | P2 | lacks |  |
| Vector | Populate 2D | P2 | lacks |  |
| Vector | Populate 3D | P2 | lacks |  |
| Vector | Closest Point | P2 | lacks |  |
| Vector | Pull Point | P2 | lacks |  |
| Curve | Line | P1 | has | node Line |
| Curve | Line SDL | P1 | lacks |  |
| Curve | Polyline | P1 | has | node Polyline |
| Curve | Rectangle | P1 | has | node Rectangle |
| Curve | Circle | P1 | has | node Circle |
| Curve | Circle CNR | P1 | lacks |  |
| Curve | Arc | P1 | lacks |  |
| Curve | Arc 3Pt | P1 | lacks |  |
| Curve | Ellipse | P1 | lacks |  |
| Curve | Polygon | P1 | lacks |  |
| Curve | Interpolate | P1 | has | node Interpolate |
| Curve | Nurbs Curve | P1 | lacks |  |
| Curve | Bezier Span | P1 | lacks |  |
| Curve | Divide Curve | P1 | has | node Divide Curve |
| Curve | Divide Length | P1 | lacks |  |
| Curve | Divide Distance | P1 | lacks |  |
| Curve | Evaluate Curve | P1 | lacks |  |
| Curve | Curve Closest Point | P1 | lacks |  |
| Curve | Length | P1 | lacks |  |
| Curve | End Points | P1 | lacks |  |
| Curve | Offset Curve | P1 | has | node Offset curve |
| Curve | Fillet | P1 | lacks |  |
| Curve | Join Curves | P1 | lacks |  |
| Curve | Explode | P1 | lacks |  |
| Curve | Extend Curve | P1 | lacks |  |
| Curve | Shatter | P1 | lacks |  |
| Curve | Project | P1 | lacks |  |
| Curve | Pull Curve | P1 | lacks |  |
| Curve | Curve | Curve | P1 | lacks |  |
| Curve | Curve | Line | P1 | lacks |  |
| Curve | Rebuild Curve | P1 | lacks |  |
| Curve | Flip Curve | P1 | lacks |  |
| Curve | Seam | P1 | lacks |  |
| Curve | Tween Curve | P1 | lacks |  |
| Curve | Perp Frames | P1 | lacks |  |
| Curve | Horizontal Frames | P1 | lacks |  |
| Curve | Curve Frames | P1 | lacks |  |
| Curve | Polygon Center | P1 | lacks |  |
| Curve | Control Points | P1 | lacks |  |
| Surface | Loft | P1 | has | node Loft |
| Surface | Sweep1 | P1 | lacks |  |
| Surface | Sweep2 | P1 | has | node Sweep2 |
| Surface | Extrude | P1 | has | node Extrude |
| Surface | Extrude Point | P1 | has | node Extrude Point |
| Surface | Extrude Linear | P1 | lacks |  |
| Surface | Revolution | P1 | lacks |  |
| Surface | Rail Revolution | P1 | lacks |  |
| Surface | Edge Surface | P1 | has | node Edge Surface |
| Surface | Network Surface | P1 | has | node Network Surface |
| Surface | Patch | P1 | has | node Patch |
| Surface | 4Point Surface | P1 | has | node 4Point Surface |
| Surface | Plane Surface | P1 | lacks |  |
| Surface | Boundary Surfaces | P1 | lacks |  |
| Surface | Ruled Surface | P1 | lacks |  |
| Surface | Pipe | P1 | lacks |  |
| Surface | Fragment Patch | P1 | lacks |  |
| Surface | Surface From Points | P1 | lacks |  |
| Surface | Offset Surface | P1 | lacks |  |
| Surface | Cap Holes | P1 | lacks |  |
| Surface | Brep Join | P1 | lacks |  |
| Surface | Deconstruct Brep | P1 | lacks |  |
| Surface | Brep Edges | P1 | lacks |  |
| Surface | Evaluate Surface | P1 | lacks |  |
| Surface | Surface Closest Point | P1 | lacks |  |
| Surface | Divide Surface | P1 | has | node Divide Surface |
| Surface | Isotrim | P1 | lacks |  |
| Surface | Surface Frames | P1 | lacks |  |
| Surface | Area | P1 | has | node Area |
| Surface | Volume | P1 | has | node Volume |
| Surface | Dimensions | P1 | lacks |  |
| Surface | Box | P1 | has | node Box |
| Surface | Center Box | P1 | lacks |  |
| Surface | Box 2Pt | P1 | partial | Box (corner and sizes) |
| Surface | Sphere | P1 | has | node Sphere |
| Surface | Cylinder | P1 | has | node Cylinder |
| Surface | Cone | P1 | lacks |  |
| Surface | Contour | P1 | has | node Contour |
| Surface | Section | P1 | lacks |  |
| Surface | Solid Union | P1 | has | node Union |
| Surface | Solid Difference | P1 | has | node Difference |
| Surface | Solid Intersection | P1 | lacks |  |
| Surface | Trim Solid | P1 | lacks |  |
| Surface | Brep | Brep | P1 | lacks |  |
| Surface | Brep | Plane | P1 | lacks |  |
| Surface | Fillet Edge | P1 | has | node Fillet |
| Surface | Copy Trim | P1 | lacks |  |
| Surface | Retrim | P1 | lacks |  |
| Surface | Untrim | P1 | lacks |  |
| Mesh | Mesh Brep | P3 | lacks |  |
| Mesh | Mesh Box | P3 | lacks |  |
| Mesh | Mesh Sphere | P3 | lacks |  |
| Mesh | Mesh Plane | P3 | lacks |  |
| Mesh | Construct Mesh | P3 | lacks |  |
| Mesh | Deconstruct Mesh | P3 | lacks |  |
| Mesh | Mesh Join | P3 | lacks |  |
| Mesh | Weld | P3 | lacks |  |
| Mesh | Unweld | P3 | lacks |  |
| Mesh | Mesh Closest Point | P3 | lacks |  |
| Mesh | Delaunay Mesh | P3 | lacks |  |
| Mesh | Voronoi | P3 | lacks |  |
| Mesh | Convex Hull | P3 | lacks |  |
| Intersect | Curve | Plane | P2 | lacks |  |
| Intersect | Brep | Curve | P2 | lacks |  |
| Intersect | Mesh | Plane | P2 | lacks |  |
| Intersect | Region Union | P2 | lacks |  |
| Intersect | Region Difference | P2 | lacks |  |
| Intersect | Region Intersection | P2 | lacks |  |
| Intersect | Split Brep | P2 | lacks |  |
| Intersect | Trim with Brep | P2 | lacks |  |
| Intersect | Collision Many|Many | P2 | lacks |  |
| Transform | Move | P2 | has | node Move |
| Transform | Rotate | P2 | partial | Rotate (about a vertical axis only) |
| Transform | Rotate Axis | P2 | partial | Rotate (vertical axis only) |
| Transform | Scale | P2 | lacks |  |
| Transform | Scale NU | P2 | lacks |  |
| Transform | Mirror | P2 | lacks |  |
| Transform | Orient | P2 | lacks |  |
| Transform | Linear Array | P2 | has | node Linear array |
| Transform | Polar Array | P2 | lacks |  |
| Transform | Rectangular Array | P2 | lacks |  |
| Transform | Curve Array | P2 | lacks |  |
| Transform | Box Morph | P2 | lacks |  |
| Transform | Surface Morph | P2 | lacks |  |
| Transform | Transform | P2 | lacks |  |
| Transform | Compound | P2 | lacks |  |
| Transform | Bend Deform | P2 | lacks |  |
| Transform | Twist | P2 | lacks |  |
| Transform | Taper | P2 | lacks |  |
| Display | Custom Preview | P3 | lacks |  |
| Display | Preview | P3 | lacks |  |
| Display | Colour Swatch | P3 | lacks |  |
| Display | Text Tag | P3 | lacks |  |
| Display | Text Tag 3D | P3 | lacks |  |
| Display | Dot Display | P3 | lacks |  |
| Display | Point List | P3 | lacks |  |
| Script | Python 3 Script | P3 | has | node Python |
| Script | C# Script | P3 | lacks |  |

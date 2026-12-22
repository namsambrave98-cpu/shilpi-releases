# Grasshopper component parity: the most used components by tab, from their public names.
# Status: has = an Akriti node does the same job; partial = a related node covers part of it; lacks = nothing yet.
gh = {
 "Params": ["Point","Vector","Curve","Surface","Brep","Mesh","Number","Integer","Boolean","Text","Colour","Geometry",
            "Number Slider","Panel","Boolean Toggle","Button","Value List","Gradient","Graph Mapper","Data Recorder"],
 "Maths": ["Addition","Subtraction","Multiplication","Division","Negative","Absolute","Power","Square Root","Modulus",
           "Sine","Cosine","Tangent","Radians","Degrees","Expression","Evaluate","Larger Than","Smaller Than","Equality",
           "Mass Addition","Average","Bounds","Remap Numbers","Round","Random","Pi","Gate And","Gate Or","Gate Not"],
 "Sets": ["Series","Range","Fibonacci","List Item","List Length","Reverse List","Sort List","Shift List","Cull Pattern",
          "Cull Index","Dispatch","Weave","Merge","Partition List","Sub List","Insert Items","Replace Items",
          "Flatten Tree","Graft Tree","Simplify Tree","Flip Matrix","Path Mapper","Tree Branch","Explode Tree",
          "Entwine","Cross Reference","Duplicate Data","Repeat Data","Sequence","Create Set","Member Index"],
 "Vector": ["Construct Point","Deconstruct","Unit X","Unit Y","Unit Z","Vector 2Pt","Amplitude","Vector Length",
            "Cross Product","Dot Product","Distance","XY Plane","XZ Plane","YZ Plane","Construct Plane",
            "Plane Normal","Deconstruct Plane","Square","Hexagonal","Rectangular","Populate 2D","Populate 3D",
            "Closest Point","Pull Point"],
 "Curve": ["Line","Line SDL","Polyline","Rectangle","Circle","Circle CNR","Arc","Arc 3Pt","Ellipse","Polygon",
           "Interpolate","Nurbs Curve","Bezier Span","Divide Curve","Divide Length","Divide Distance","Evaluate Curve",
           "Curve Closest Point","Length","End Points","Offset Curve","Fillet","Join Curves","Explode","Extend Curve",
           "Shatter","Project","Pull Curve","Curve | Curve","Curve | Line","Rebuild Curve","Flip Curve","Seam",
           "Tween Curve","Perp Frames","Horizontal Frames","Curve Frames","Polygon Center","Control Points"],
 "Surface": ["Loft","Sweep1","Sweep2","Extrude","Extrude Point","Extrude Linear","Revolution","Rail Revolution",
             "Edge Surface","Network Surface","Patch","4Point Surface","Plane Surface","Boundary Surfaces",
             "Ruled Surface","Pipe","Fragment Patch","Surface From Points","Offset Surface","Cap Holes","Brep Join",
             "Deconstruct Brep","Brep Edges","Evaluate Surface","Surface Closest Point","Divide Surface","Isotrim",
             "Surface Frames","Area","Volume","Dimensions","Box","Center Box","Box 2Pt","Sphere","Cylinder","Cone",
             "Contour","Section","Solid Union","Solid Difference","Solid Intersection","Trim Solid","Brep | Brep",
             "Brep | Plane","Fillet Edge","Copy Trim","Retrim","Untrim"],
 "Mesh": ["Mesh Brep","Mesh Box","Mesh Sphere","Mesh Plane","Construct Mesh","Deconstruct Mesh","Mesh Join",
          "Weld","Unweld","Mesh Closest Point","Delaunay Mesh","Voronoi","Convex Hull"],
 "Intersect": ["Curve | Plane","Brep | Curve","Mesh | Plane","Region Union","Region Difference","Region Intersection",
               "Split Brep","Trim with Brep","Shatter","Collision Many|Many"],
 "Transform": ["Move","Rotate","Rotate Axis","Scale","Scale NU","Mirror","Orient","Linear Array","Polar Array",
               "Rectangular Array","Curve Array","Box Morph","Surface Morph","Project","Transform","Compound",
               "Bend Deform","Twist","Taper"],
 "Display": ["Custom Preview","Preview","Colour Swatch","Text Tag","Text Tag 3D","Dot Display","Point List"],
 "Script": ["Python 3 Script","C# Script","Expression"],
}
has = {"Point":"Point","Number":"Number","Number Slider":"Number","Text":"Text","Panel":"Text","Addition":"Add",
       "Subtraction":"Subtract","Multiplication":"Multiply","Division":"Divide","Series":"Series",
       "Construct Point":"Point","Line":"Line","Rectangle":"Rectangle","Circle":"Circle","Interpolate":"Interpolate",
       "Divide Curve":"Divide Curve","Offset Curve":"Offset curve","Loft":"Loft","Sweep2":"Sweep2",
       "Extrude":"Extrude","Extrude Point":"Extrude Point","Edge Surface":"Edge Surface",
       "Network Surface":"Network Surface","Patch":"Patch","4Point Surface":"4Point Surface","Area":"Area",
       "Volume":"Volume","Box":"Box","Sphere":"Sphere","Cylinder":"Cylinder","Contour":"Contour",
       "Solid Union":"Union","Solid Difference":"Difference","Fillet Edge":"Fillet","Move":"Move",
       "Linear Array":"Linear array","Python 3 Script":"Python","Graft Tree":"Graft Tree","Flatten Tree":"Flatten Tree",
       "Simplify Tree":"Simplify Tree","Flip Matrix":"Flip Matrix","Tree Branch":"Tree Branch","Entwine":"Entwine",
       "Merge":"Merge","Partition List":"Partition List","List Item":"List Item","List Length":"List Length",
       "Reverse List":"Reverse List","Shift List":"Shift List","Sort List":"Sort List","Range":"Range",
       "Polyline":"Polyline","Divide Surface":"Divide Surface"}
partial = {"Rotate":"Rotate (about a vertical axis only)","Vector 2Pt":"Vector (point plus offsets)",
           "Rotate Axis":"Rotate (vertical axis only)","Box 2Pt":"Box (corner and sizes)"}
prio = {"Surface":"P1","Curve":"P1","Sets":"P1","Params":"P2","Maths":"P2","Vector":"P2","Transform":"P2",
        "Intersect":"P2","Mesh":"P3","Display":"P3","Script":"P3"}
rows=[]; c={"has":0,"partial":0,"lacks":0}; per={}; seen=set()
for tab, comps in gh.items():
    for n in comps:
        if n in seen: continue
        seen.add(n)
        st = "has" if n in has else ("partial" if n in partial else "lacks")
        note = ("node " + has[n]) if n in has else partial.get(n,"")
        c[st]+=1; per.setdefault(tab,{"has":0,"partial":0,"lacks":0})[st]+=1
        rows.append((tab, n, prio[tab], st, note))
out=["# Grasshopper component parity","",
"Build order for Akriti's node editor. This lists the most used Grasshopper components by tab, by their public names, written from memory and still to be checked against McNeel's component reference. It is not the full set: Grasshopper ships well over a thousand components. Nothing here comes from Grasshopper's code, icons or help.","",
"Grasshopper itself and its SDK only run inside an installed, licensed Rhino, so Akriti has its own node engine with nodes that do the same jobs. Data trees work as in Grasshopper: branches with paths such as {0;2}, matched branch by branch, with the last branch repeating for shorter inputs. Load the example with the startup line \"graph trees\".","",
f"Totals: {len(rows)} components listed. has {c['has']}, partial {c['partial']}, lacks {c['lacks']}.","",
"| Tab | Priority | has | partial | lacks |","|---|---|---|---|---|"]
for tab in gh: out.append(f"| {tab} | {prio[tab]} | {per[tab]['has']} | {per[tab]['partial']} | {per[tab]['lacks']} |")
out += ["","| Tab | Component | Priority | Status | Akriti |","|---|---|---|---|---|"]
for r in rows: out.append("| "+" | ".join(r)+" |")
open('/home/user/akriti/docs/parity/GRASSHOPPER_COMPONENTS.md','w').write("\n".join(out)+"\n")
print(len(rows), c)

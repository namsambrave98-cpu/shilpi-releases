// Grasshopper's side of the link, through its public SDK only. Inputs are set the way
// McNeel's own Rhino.Compute sets them (volatile data on an expired parameter), so the
// definition's stored geometry is never replaced and saving the file keeps it as it was.
// Sliders, toggles, lists and panels move on the canvas, exactly as if dragged there.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using Grasshopper;
using Grasshopper.Kernel;
using Grasshopper.Kernel.Data;
using Grasshopper.Kernel.Parameters;
using Grasshopper.Kernel.Special;
using Grasshopper.Kernel.Types;
using Rhino;
using Rhino.Geometry;

namespace AkritiLink
{
    public sealed class GrasshopperHost : Host
    {
        const int MaxItems = 20000;      // geometry items in one result
        const int MaxLines = 200;        // lines of values from one output

        sealed class Watched
        {
            public GH_Document Doc;
            public HashSet<string> Hidden = new();
            // Geometry inputs that Akriti fills: what goes in, and the first item as Grasshopper stored it.
            public Dictionary<Guid, List<GeometryBase>> Fill = new();
            public Dictionary<Guid, object> Stored = new();
            public int Refills;
        }

        readonly Dictionary<string, Watched> watched = new();
        bool serverEvents;
        // Read from the link's thread too, so it is kept here and refreshed on Rhino's own.
        double unitsToMillimetres = 1.0;

        public GrasshopperHost()
        {
            RefreshUnits();
            RhinoApp.Closing += (s, e) => Dispose();
            Start("Rhino " + RhinoApp.Version);
        }

        void RefreshUnits()
        {
            var doc = RhinoDoc.ActiveDoc;
            double k = doc == null ? 1.0 : RhinoMath.UnitScale(doc.ModelUnitSystem, UnitSystem.Millimeters);
            System.Threading.Volatile.Write(ref unitsToMillimetres, k > 0 && Json.Finite(k) ? k : 1.0);
        }

        protected override double MillimetresPerUnit => System.Threading.Volatile.Read(ref unitsToMillimetres);

        protected override void Run(Action a) => RhinoApp.InvokeOnUiThread(a);

        protected override void Connected(bool on)
        {
            RefreshUnits();
            if (on)
            {
                RhinoApp.WriteLine("Akriti is connected to Grasshopper.");
                FollowDocuments();
                return;
            }
            foreach (string id in watched.Keys.ToList()) Unwatch(id);
        }

        // Akriti may connect while Grasshopper is still starting, so this is tried again with every list.
        void FollowDocuments()
        {
            if (serverEvents || Instances.DocumentServer == null) return;
            serverEvents = true;
            Instances.DocumentServer.DocumentAdded += (s, d) => SendDocuments();
            Instances.DocumentServer.DocumentRemoved += (s, d) =>
            {
                string id = d.DocumentID.ToString("D");
                if (watched.ContainsKey(id))
                {
                    Unwatch(id);
                    SendClosed(id);
                }
                SendDocuments();
            };
        }

        // ---- documents

        static GH_Document Find(string id) =>
            Instances.DocumentServer?.FirstOrDefault(d => d.DocumentID.ToString("D") == id);

        static string NameOf(GH_Document d) =>
            string.IsNullOrEmpty(d.FilePath) ? (d.DisplayName ?? "Untitled").TrimEnd('*') : System.IO.Path.GetFileNameWithoutExtension(d.FilePath);

        protected override IEnumerable<(string id, string name, string path)> Documents()
        {
            FollowDocuments();
            var server = Instances.DocumentServer;
            return server == null
                ? Enumerable.Empty<(string, string, string)>()
                : server.Select(d => (d.DocumentID.ToString("D"), NameOf(d), d.FilePath ?? "")).ToList();
        }

        protected override string Open(string path)
        {
            var doc = Instances.DocumentServer.AddDocument(path, true);
            if (doc == null) throw new InvalidOperationException("Grasshopper could not open " + System.IO.Path.GetFileName(path) + ".");
            return doc.DocumentID.ToString("D");
        }

        protected override void Watch(string id)
        {
            RefreshUnits();
            var doc = Find(id) ?? throw new InvalidOperationException("That definition is no longer open in Grasshopper.");
            if (!watched.TryGetValue(id, out var w))
            {
                watched[id] = w = new Watched { Doc = doc };
                doc.SolutionEnd += SolutionEnded;
            }
            doc.Enabled = true;
            SendDefinition(Describe(w));
            // A definition that has already solved is shown as it stands; a new one solves first.
            if (doc.SolutionState == GH_ProcessStep.PostProcess) Report(w);
            else if (doc.SolutionState != GH_ProcessStep.Process) doc.NewSolution(false);
        }

        protected override void Unwatch(string id)
        {
            if (!watched.Remove(id, out var w)) return;
            w.Doc.SolutionEnd -= SolutionEnded;
            if (w.Fill.Count == 0) return;
            // The definition's own geometry comes back.
            foreach (Guid g in w.Fill.Keys)
                if (w.Doc.FindObject(g, true) is IGH_Param p)
                {
                    ClearContext(p);
                    p.ExpireSolution(false);
                }
            w.Fill.Clear();
            if (Find(id) != null) w.Doc.ScheduleSolution(5);
        }

        protected override void HideOutputs(string id, HashSet<string> hidden)
        {
            if (!watched.TryGetValue(id, out var w)) return;
            w.Hidden = hidden;
            SendDefinition(Describe(w));
            Report(w);
        }

        protected override void Solve(string id)
        {
            if (!watched.TryGetValue(id, out var w)) return;
            w.Doc.Enabled = true;
            if (w.Doc.SolutionState != GH_ProcessStep.Process) w.Doc.NewSolution(true);
        }

        // ---- solving

        protected override void ChangesWaiting(string id)
        {
            if (!watched.TryGetValue(id, out var w)) return;
            w.Doc.Enabled = true;
            if (w.Doc.SolutionState == GH_ProcessStep.Process)
            {
                // Rhino lets messages through during long solutions; wait for this one to end.
                w.Doc.ScheduleSolution(5, d => Apply(w, id));
                return;
            }
            if (Apply(w, id)) w.Doc.NewSolution(false);
        }

        bool Apply(Watched w, string id)
        {
            var changes = TakeChanges(id);
            foreach (var c in changes)
                if (Guid.TryParse(c.Input, out Guid g) && w.Doc.FindObject(g, true) is IGH_DocumentObject o)
                    Set(w, o, c);
            w.Refills = 0;
            if (changes.Count > 0) Instances.InvalidateCanvas();  // sliders are seen to move
            return changes.Count > 0;
        }

        void Set(Watched w, IGH_DocumentObject o, InputChange c)
        {
            switch (o)
            {
                case GH_NumberSlider s when c.Value is double v:
                    s.SetSliderValue(ToDecimal(v));
                    s.ExpireSolution(false);
                    return;
                case GH_BooleanToggle t when c.On is bool b:
                    t.Value = b;
                    t.ExpireSolution(false);
                    return;
                case GH_ValueList l when c.Choice is int n && n >= 0 && n < l.ListItems.Count:
                    for (int i = 0; i < l.ListItems.Count; i++) l.ListItems[i].Selected = i == n;
                    l.ExpireSolution(false);
                    return;
                case GH_Panel p when c.Text != null:
                    p.UserText = c.Text;
                    p.ExpireSolution(false);
                    return;
                case IGH_Param p:
                    if (c.Geometry is bool take)
                    {
                        if (take) w.Fill[p.InstanceGuid] = c.Items;
                        else w.Fill.Remove(p.InstanceGuid);
                        if (take) Fill(w, p);
                        else
                        {
                            w.Stored.Remove(p.InstanceGuid);
                            ClearContext(p);
                            p.ExpireSolution(false);
                        }
                        return;
                    }
                    IGH_Goo goo = c.Value is double d
                        ? p is Param_Integer || TypeOf(p) == "Integer" ? new GH_Integer((int)Math.Round(d)) : new GH_Number(d)
                        : c.On is bool on ? new GH_Boolean(on)
                        : c.Text != null ? new GH_String(c.Text) : null;
                    if (goo != null) Give(p, new[] { goo });
                    return;
            }
        }

        static decimal ToDecimal(double v) => Math.Abs(v) < 7e27 ? (decimal)v : 0m;

        void Fill(Watched w, IGH_Param p)
        {
            bool single = p is Param_Surface;
            Give(p, w.Fill[p.InstanceGuid].Select(g => ToGoo(g, single)).Where(g => g != null).ToArray());
            w.Stored[p.InstanceGuid] = First(p);
        }

        static object First(IGH_Param p) => p.VolatileData.AllData(false).FirstOrDefault();

        static void Give(IGH_Param p, IReadOnlyList<IGH_Goo> items)
        {
            if (p is IGH_ContextualParameter context)
            {
                // A "Get ..." component: the values Grasshopper Player would have asked for.
                context.AssignContextualData(Plain(TypeOf(p), items));
                p.ExpireSolution(false);
                return;
            }
            p.VolatileData.Clear();
            p.ExpireSolution(false);  // recalculates what follows, without starting yet
            var path = new GH_Path(0);
            for (int i = 0; i < items.Count; i++) p.AddVolatileData(path, i, items[i]);
        }

        static void ClearContext(IGH_Param p)
        {
            // Public on these components in later Rhino 8 releases and Rhino 9, but not in the first SDK.
            if (p is IGH_ContextualParameter) p.GetType().GetMethod("ClearContextualData", Type.EmptyTypes)?.Invoke(p, null);
        }

        // "Get ..." components take plain values, not Grasshopper's wrappers.
        static System.Collections.IEnumerable Plain(string type, IReadOnlyList<IGH_Goo> items) => type switch
        {
            "Number" => items.OfType<GH_Number>().Select(x => x.Value).ToArray(),
            "Integer" => items.OfType<GH_Integer>().Select(x => x.Value).ToArray(),
            "Boolean" => items.OfType<GH_Boolean>().Select(x => x.Value).ToArray(),
            "Text" => items.OfType<GH_String>().Select(x => x.Value).ToArray(),
            "Point" => items.OfType<GH_Point>().Select(x => x.Value).ToArray(),
            "Line" => items.OfType<GH_Curve>().Select(x => new Line(x.Value.PointAtStart, x.Value.PointAtEnd)).ToArray(),
            _ => items.Select(GH_Convert.ToGeometryBase).Where(g => g != null).ToArray()
        };

        static IGH_Goo ToGoo(GeometryBase g, bool surface) => g switch
        {
            Rhino.Geometry.Point p => new GH_Point(p.Location),
            Curve c => new GH_Curve(c),
            Brep b => surface && b.Faces.Count == 1 ? new GH_Surface(b) : new GH_Brep(b),
            Extrusion e => new GH_Brep(e.ToBrep()),
            Surface s => surface ? new GH_Surface(s) : new GH_Brep(s.ToBrep()),
            _ => null
        };

        void SolutionEnded(object sender, GH_SolutionEventArgs e)
        {
            var w = watched.Values.FirstOrDefault(x => ReferenceEquals(x.Doc, sender) || ReferenceEquals(x.Doc, e.Document));
            if (w == null) return;
            // A full recalculation (F5) puts the definition's own geometry back: fill Akriti's in again.
            bool lost = w.Fill.Keys.Any(g => w.Doc.FindObject(g, true) is IGH_Param p && p is not IGH_ContextualParameter &&
                                             w.Stored.TryGetValue(g, out object was) && !ReferenceEquals(First(p), was));
            if (lost && w.Refills < 2)
            {
                w.Refills++;
                w.Doc.ScheduleSolution(1, d =>
                {
                    foreach (Guid g in w.Fill.Keys)
                        if (d.FindObject(g, true) is IGH_Param p) Fill(w, p);
                });
                return;
            }
            if (!lost) w.Refills = 0;
            try
            {
                RefreshUnits();
                SendDefinition(Describe(w));
                Report(w);
            }
            catch (Exception x)
            {
                SendError("Could not read the result: " + x.Message);
            }
        }

        // ---- describing a definition

        static string TypeOf(IGH_Param p) => p.TypeName ?? "";

        static string Accepts(IGH_Param p) => p switch
        {
            Param_Point _ => "point",
            Param_Curve _ or Param_Line _ or Param_Circle _ or Param_Arc _ or Param_Rectangle _ => "curve",
            Param_Surface _ => "surface",
            Param_Brep _ => "polysurface",
            Param_Geometry _ => "any",
            IGH_ContextualParameter _ => TypeOf(p) switch
            {
                "Point" => "point",
                "Curve" or "Line" => "curve",
                "Surface" => "surface",
                "Brep" => "polysurface",
                "Geometry" => "any",
                _ => ""
            },
            _ => ""
        };

        static string Clean(string s) => (s ?? "").Replace("RH_IN:", "").Replace("RH_OUT:", "").Replace("RH_IN", "").Replace("RH_OUT", "").Trim();

        static string NameOf(IGH_DocumentObject o)
        {
            if (o is GH_NumberSlider s && !string.IsNullOrWhiteSpace(s.ImpliedNickName)) return s.ImpliedNickName.Trim();
            if (string.IsNullOrWhiteSpace(o.NickName) && o is IGH_Param p && p.Recipients.Count > 0) return p.Recipients[0].NickName;
            return string.IsNullOrWhiteSpace(o.NickName) ? o.Name : o.NickName.Trim();
        }

        InputInfo Input(Watched w, IGH_DocumentObject o)
        {
            var i = new InputInfo { Id = o.InstanceGuid.ToString("D"), Name = NameOf(o) };
            switch (o)
            {
                case GH_NumberSlider s:
                    i.Kind = s.Slider.Type == Grasshopper.GUI.Base.GH_SliderAccuracy.Float ? "number" : "integer";
                    i.Slider = true;
                    i.Value = (double)s.Slider.Value;
                    i.Min = (double)s.Slider.Minimum;
                    i.Max = (double)s.Slider.Maximum;
                    i.Decimals = s.Slider.DecimalPlaces;
                    return i;
                case GH_BooleanToggle t:
                    i.Kind = "toggle";
                    i.On = t.Value;
                    return i;
                case GH_ValueList l:
                    if (l.ListMode == GH_ValueListMode.CheckList || l.ListItems.Count == 0) return null;
                    i.Kind = "choice";
                    i.Choices = l.ListItems.Select(x => x.Name).ToList();
                    i.Choice = Math.Max(0, l.ListItems.FindIndex(x => x.Selected));
                    return i;
                case GH_Panel p:
                    if (p.SourceCount > 0 || p.Recipients.Count == 0) return null;  // a note, or a display
                    i.Kind = "text";
                    i.Text = p.UserText ?? "";
                    return i;
                case IGH_Param p when p.SourceCount == 0 && p.Kind == GH_ParamKind.floating:
                    i.Accepts = Accepts(p);
                    if (i.Accepts != "")
                    {
                        i.Kind = "geometry";
                        i.Own = w.Fill.ContainsKey(p.InstanceGuid) ? 0 : p.VolatileDataCount;
                        return i;
                    }
                    object first = First(p);
                    string type = TypeOf(p);
                    if (p.VolatileDataCount > 1) return null;  // lists of numbers stay in Grasshopper
                    if (p is Param_Number || type == "Number") i.Value = first is GH_Number n ? n.Value : 0;
                    else if (p is Param_Integer || type == "Integer") (i.Kind, i.Value) = ("integer", first is GH_Integer n ? n.Value : 0);
                    else if (p is Param_Boolean || type == "Boolean") (i.Kind, i.On) = ("toggle", first is GH_Boolean b && b.Value);
                    else if (p is Param_String || type == "Text") (i.Kind, i.Text) = ("text", first is GH_String t ? t.Value ?? "" : "");
                    else return null;
                    return i;
                default:
                    return null;
            }
        }

        // Floating objects with nothing going in are where a definition starts.
        static bool IsStart(IGH_DocumentObject o) =>
            o is IGH_Param p && p.SourceCount == 0 && p.Kind == GH_ParamKind.floating && o is not GH_Panel && p.Recipients.Count > 0;

        DefinitionInfo Describe(Watched w)
        {
            var doc = w.Doc;
            var d = new DefinitionInfo { Id = doc.DocumentID.ToString("D"), Name = NameOf(doc), Path = doc.FilePath ?? "" };
            var groups = doc.Objects.OfType<GH_Group>().ToList();
            var markedIn = new Dictionary<Guid, string>();
            var heading = new Dictionary<Guid, string>();
            foreach (var g in groups)
            {
                string nick = g.NickName ?? "";
                if (nick.Contains("RH_OUT")) continue;
                foreach (Guid id in g.ObjectIDs)
                    if (nick.Contains("RH_IN")) markedIn[id] = Clean(nick);
                    else if (!string.IsNullOrWhiteSpace(nick) && nick != "Group") heading[id] = nick.Trim();
            }
            var inputs = new List<(InputInfo info, float y, float x)>();
            foreach (var o in doc.Objects)
            {
                if (o is GH_Group || o is IGH_ActiveObject a && a.Locked) continue;
                var i = Input(w, o);
                if (i == null)
                {
                    if (IsStart(o)) d.Other.Add(NameOf(o));
                    continue;
                }
                if (markedIn.TryGetValue(o.InstanceGuid, out string name))
                {
                    i.Marked = true;
                    if (name != "") i.Name = name;
                }
                if (o is IGH_ContextualParameter) i.Marked = true;
                if (heading.TryGetValue(o.InstanceGuid, out string h)) i.Group = h;
                var at = o.Attributes?.Pivot ?? System.Drawing.PointF.Empty;
                inputs.Add((i, at.Y, at.X));
            }
            d.Inputs = inputs.OrderByDescending(i => i.info.Marked).ThenBy(i => i.y).ThenBy(i => i.x).Select(i => i.info).ToList();
            foreach (var (p, info) in Outputs(w)) d.Outputs.Add(info);
            return d;
        }

        // ---- reading the result

        // Outputs set up on purpose when there are any (RH_OUT groups, Context Bake and Context Print);
        // otherwise whatever Grasshopper previews in Rhino.
        List<(IGH_Param param, OutputInfo info)> Outputs(Watched w)
        {
            var doc = w.Doc;
            var list = new List<(IGH_Param, OutputInfo)>();
            void Add(IGH_Param p, string name, string source, bool marked)
            {
                string id = p.InstanceGuid.ToString("D");
                if (list.Any(x => x.Item2.Id == id)) return;
                list.Add((p, new OutputInfo { Id = id, Name = name, Source = source, Marked = marked, Shown = !w.Hidden.Contains(id) }));
            }
            foreach (var g in doc.Objects.OfType<GH_Group>().Where(g => (g.NickName ?? "").Contains("RH_OUT")))
                foreach (var o in g.Objects())
                    if (o is IGH_Param p) Add(p, Clean(g.NickName) is { Length: > 0 } n ? n : NameOf(p), "", true);
                    else if (o is IGH_Component c)
                        foreach (var q in c.Params.Output)
                            Add(q, c.Params.Output.Count == 1 && Clean(g.NickName) != "" ? Clean(g.NickName) : NameOf(q), NameOf(c), true);
            foreach (var o in doc.Objects)
                if (o is IGH_Component c && !c.Locked && c.GetType().Name is "ContextBakeComponent" or "ContextPrintComponent" && c.Params.Input.Count > 0)
                    Add(c.Params.Input[0], NameOf(c.Params.Input[0]), NameOf(c), true);
            if (list.Count > 0) return list;

            foreach (var o in doc.Objects)
            {
                if (o is not IGH_PreviewObject v || !v.IsPreviewCapable || v.Hidden) continue;
                if (o is IGH_ActiveObject a && a.Locked) continue;
                if (o is IGH_Param p)
                {
                    if (p.SourceCount > 0) Add(p, NameOf(p), "", false);  // an input's own geometry is not a result
                }
                else if (o is IGH_Component c)
                {
                    foreach (var q in c.Params.Output) Add(q, c.Params.Output.Count == 1 ? NameOf(c) : NameOf(q), NameOf(c), false);
                }
            }
            return list;
        }

        void Report(Watched w)
        {
            var doc = w.Doc;
            var r = new ResultInfo { Id = doc.DocumentID.ToString("D"), Ms = doc.SolutionSpan.TotalMilliseconds };
            var pack = new GeometryPack.Builder(MillimetresPerUnit);
            bool full = false;
            foreach (var (param, info) in Outputs(w))
            {
                int count = 0;
                var lines = new List<string>();
                foreach (GH_Path path in param.VolatileData.Paths)
                {
                    int index = 0;
                    foreach (object item in param.VolatileData.get_Branch(path))
                    {
                        var geometry = ToGeometry(item);
                        if (geometry != null)
                        {
                            count++;
                            if (!info.Shown) { }
                            else if (pack.Count < MaxItems) pack.Add(geometry, info.Id, info.Name, path.ToString(true), index);
                            else full = true;
                        }
                        else if (info.Marked && item is IGH_Goo goo && lines.Count < MaxLines && item is not IGH_GeometricGoo)
                            lines.Add(goo.ToString());
                        index++;
                    }
                }
                r.Counts.Add((info.Id, count));
                if (lines.Count > 0) r.Values.Add((info.Name, lines));
            }
            // Panels that show something are read out too: that is where definitions put areas and totals.
            foreach (var panel in doc.Objects.OfType<GH_Panel>())
                if (panel.SourceCount > 0 && !panel.Locked)
                {
                    var lines = panel.VolatileData.AllData(false).Take(MaxLines).Select(g => g?.ToString() ?? "").ToList();
                    if (lines.Count > 0) r.Values.Add((NameOf(panel), lines));
                }
            foreach (var a in doc.ActiveObjects())
                foreach (var (level, name) in new[] { (GH_RuntimeMessageLevel.Error, "error"), (GH_RuntimeMessageLevel.Warning, "warning") })
                    foreach (string text in a.RuntimeMessages(level).Take(3))
                        if (r.Notes.Count < 100) r.Notes.Add((name, NameOf(a), text));
            if (!GH_Document.EnableSolutions)
                r.Notes.Add(("warning", "Grasshopper", "The solver is locked, so nothing is recalculated."));
            if (full) r.Notes.Add(("warning", "Akriti link", "Only the first " + MaxItems.ToString(CultureInfo.InvariantCulture) + " items are shown in Akriti."));
            r.Geometry = pack.ToBytes();
            SendResult(r);
        }

        static GeometryBase ToGeometry(object item)
        {
            GeometryBase g;
            try
            {
                g = item switch
                {
                    null => null,
                    GH_Point p => new Rhino.Geometry.Point(p.Value),
                    GH_Line l => l.Value.IsValid ? new LineCurve(l.Value) : null,
                    GH_Circle c => new ArcCurve(c.Value),
                    GH_Arc a => new ArcCurve(a.Value),
                    GH_Rectangle q => q.Value.ToNurbsCurve(),
                    GH_Box b => b.Value.ToBrep(),
                    GH_Curve c => c.Value,
                    GH_Surface s => s.Value,
                    GH_Brep b => b.Value,
                    GH_Mesh m => m.Value,
                    GH_SubD s => s.Value?.ToBrep(),
                    // Numbers, text, planes and vectors are no geometry to place.
                    GH_Number _ or GH_Integer _ or GH_String _ or GH_Boolean _ or GH_Plane _ or GH_Vector _ or GH_Colour _ => null,
                    IGH_GeometricGoo o => GH_Convert.ToGeometryBase(o),
                    _ => null
                };
            }
            catch (Exception)
            {
                return null;  // one odd item does not stop the rest
            }
            return g != null && g.IsValid ? g : null;
        }
    }
}

// DWG or DXF objects to .akd records.
using ACadSharp;
using ACadSharp.Entities;
using ACadSharp.Objects;
using ACadSharp.Tables;
using ACadSharp.Types.Units;
using CSMath;
using System.Text;

namespace AkritiDwg;

sealed class Reader {
  readonly CadDocument doc;
  public readonly Dictionary<string, int> Skipped = new();
  readonly Dictionary<ulong, string> groups = new();

  public Reader(CadDocument d) {
    doc = d;
    int n = 0;
    try {
      if (d.Groups != null) foreach (var g in d.Groups) { ++n; foreach (var e in g.Entities) if (e != null) groups.TryAdd(e.Handle, string.IsNullOrEmpty(g.Name) ? "*A" + n : g.Name); }
    } catch (Exception) { }
  }

  // A DWG keeps the current line weight as a code (29 by layer, 30 by block, 31 default, else a place
  // in the list of weights); the library hands that code over as it is. DXF has the weight itself.
  static readonly int[] weights = { 0, 5, 9, 13, 15, 18, 20, 25, 30, 35, 40, 50, 53, 60, 70, 80, 90, 100, 106, 120, 140, 158, 200, 211 };
  public static bool Coded;
  public static int Weight(ACadSharp.Header.CadHeader h) {
    int w = (int)h.CurrentEntityLineWeight;
    return !Coded || w < 0 ? w : w == 29 ? -1 : w == 30 ? -2 : w < weights.Length ? weights[w] : -3;
  }
  public static void SetWeight(ACadSharp.Header.CadHeader h, int w, bool coded) {
    int i = Array.IndexOf(weights, w);
    h.CurrentEntityLineWeight = (LineWeightType)(short)(!coded ? w : w == -1 ? 29 : w == -2 ? 30 : w == -3 || i < 0 ? 31 : i);
  }
  public static string Lt(LineType l) => l == null ? "ByLayer" : l.Name;
  public static string Tc(Color c) => c.IsTrueColor ? ((c.R << 16) | (c.G << 8) | c.B).ToString() : "-";
  public static int Ix(Color c) => c.IsTrueColor ? 7 : c.IsByLayer ? 256 : c.IsByBlock ? 0 : Math.Clamp((int)c.Index, 0, 256);

  static double[] P(XYZ p) => new[] { p.X, p.Y };
  static double[] P(XY p) => new[] { p.X, p.Y };
  // Objects drawn from behind (normal down) are mirrored left to right.
  static bool Flip(XYZ n) => n.Z < 0;
  static double[] P(XYZ p, bool f) => new[] { f ? -p.X : p.X, p.Y };

  // Dimensions may carry their own settings on top of their style, by the numbers DWG has for them.
  // They go out as "40=50;140=2.5"; core/src/draft/note.cpp knows what each means.
  public const string Own = " (own ";                    // styles earlier versions made for them
  string OwnCodes(Entity d) {
    if (!d.ExtendedData.TryGet("ACAD", out var x)) return "";
    return Codes.Write(Codes.Own(doc, x).Where(k => Codes.Known.Contains(k.Key)));
  }

  // Pages of PDFs come out as attached drawings, "file.pdf" or "file.pdf|page".
  readonly Dictionary<ulong, string> pageNames = new();
  readonly Dictionary<string, string> pageFiles = new(StringComparer.OrdinalIgnoreCase);
  string PageName(ACadSharp.Objects.PdfUnderlayDefinition d) {
    if (pageNames.TryGetValue(d.Handle, out var had)) return had;
    string page = string.IsNullOrEmpty(d.Page) ? "1" : d.Page, stem = Path.GetFileNameWithoutExtension(d.File.Replace('\\', '/'));
    string n = string.IsNullOrEmpty(d.Name) ? stem + (page == "1" ? "" : " - page " + page) : d.Name, name = n.Replace('|', '_');
    for (int k = 1; pageFiles.ContainsKey(name) || doc.BlockRecords.Contains(name); ++k) name = n + "-" + k;
    pageFiles[name] = page == "1" ? d.File : d.File + "|" + page;
    return pageNames[d.Handle] = name;
  }
  public static (string file, string page)? PdfPath(string p) {
    int i = p.LastIndexOf('|');
    var (f, n) = i > 0 ? (p[..i], p[(i + 1)..]) : (p, "1");
    return f.EndsWith(".pdf", StringComparison.OrdinalIgnoreCase) ? (f, n) : null;
  }

  public string Everything() {
    // Objects first: they decide which extra dimension styles there are.
    var body = new StringBuilder();
    foreach (var b in doc.BlockRecords) {
      if (b.Name.StartsWith("*Model_Space", StringComparison.OrdinalIgnoreCase) || b.Name.StartsWith("*Paper_Space", StringComparison.OrdinalIgnoreCase)) continue;
      if (Dependent(b)) continue;                                                  // belongs to an attached drawing, which is read on its own
      body.Append("B\t").Append(T.Esc(b.Name)).Append('\t').Append(T.Str(b.BlockEntity.BasePoint.X)).Append('\t').Append(T.Str(b.BlockEntity.BasePoint.Y)).Append('\t').Append(T.Esc(b.BlockEntity.Comments ?? ""));
      if (Xref(b)) body.Append('\t').Append(T.Esc(b.BlockEntity.XRefPath)).Append(b.Flags.HasFlag(ACadSharp.Blocks.BlockTypeFlags.XRefOverlay) ? "\t1" : "\t0").Append(b.IsUnloaded ? "\t1" : "\t0");
      body.Append('\n');
      if (!Xref(b)) foreach (var r in Records(b, "")) r.Write(body);
      body.Append("/B\n");
    }
    foreach (var r in Records(doc.ModelSpace, "")) r.Write(body);
    foreach (var l in Layouts()) foreach (var r in Records(l.AssociatedBlock, l.Name)) r.Write(body);
    var under = new StringBuilder();
    foreach (var (n, f) in pageFiles) under.Append("B\t").Append(T.Esc(n)).Append("\t0\t0\t\t").Append(T.Esc(f)).Append("\t0\t0\n/B\n");
    var o = new StringBuilder("AKRITI-DRAWING\t1\n");
    void row(string t, params object[] f) { o.Append(t); foreach (var x in f) o.Append('\t').Append(x switch { double d => T.Str(d), bool b => b ? "1" : "0", string s => T.Esc(s), null => "", _ => x.ToString() }); o.Append('\n'); }
    var h = doc.Header;
    var cc = h.CurrentEntityColor;
    row("U", (int)h.LinearUnitFormat, (int)h.LinearUnitPrecision, (int)h.AngularUnit, (int)h.AngularUnitPrecision, h.InsUnits.ToString(), h.LineTypeScale, h.TextHeightDefault, (int)h.PointDisplayMode, h.PointDisplaySize,
        h.CurrentLayerName ?? "0", h.CurrentTextStyleName ?? "Standard", h.CurrentDimensionStyleName ?? "Standard", Ix(cc), Tc(cc), h.CurrentLineTypeName ?? "ByLayer", Weight(h), h.CurrentEntityLinetypeScale, (int)h.MeasurementUnits == 1,
        doc.BlockRecords.Any(b => b.Layout != null && b.Entities.Any(e => Cells(e) != null)));
    foreach (var l in doc.LineTypes) if (l.Name is not ("ByLayer" or "ByBlock")) row("T", l.Name, string.Join(",", l.Segments.Select(s => T.Str(s.Length))), l.Description);
    foreach (var l in doc.Layers) row("L", l.Name, Math.Max(1, Math.Abs(Ix(l.Color)) is 256 or 0 ? 7 : Math.Abs(Ix(l.Color))), Tc(l.Color), Lt(l.LineType), (int)l.LineWeight, l.IsOn, l.Flags.HasFlag(LayerFlags.Frozen), l.Flags.HasFlag(LayerFlags.Locked), l.PlotFlag, 0, "");
    foreach (var s in doc.TextStyles) if (!s.IsShapeFile && s.Name != "") row("S", s.Name, string.IsNullOrEmpty(s.Filename) ? "txt.shx" : s.Filename, s.Height, s.Width, s.ObliqueAngle);
    foreach (var d in doc.DimensionStyles) row("D", d.Name, d.Style?.Name ?? "Standard", d.ScaleFactor, d.ArrowSize, d.TextHeight, d.DimensionLineGap, d.ExtensionLineOffset, d.ExtensionLineExtension, d.LinearScaleFactor, d.DimensionLineIncrement,
        Math.Clamp((int)d.LinearUnitFormat, 1, 6), (int)d.DecimalPlaces, d.Prefix ?? "", d.Suffix ?? "", Arrow(d), (int)d.TextVerticalAlignment != 0, !d.TextInsideHorizontal, ((int)d.ZeroHandling & 8) == 0,
        Codes.Write(Codes.Of(d)), Words(d));
    foreach (var l in Layouts()) {
      double w = l.PaperWidth, q = l.PaperHeight;
      // Margins and offsets are given for the sheet as it lies in the printer.
      bool turned = ((int)l.PaperRotation & 1) == 1;
      if (turned) (w, q) = (q, w);
      bool real = w >= 10 && q >= 10;
      if (!real) (w, q) = (420, 297);
      var m = l.UnprintableMargin;
      double left = turned ? m.Bottom : m.Left, bottom = turned ? m.Right : m.Bottom, right = turned ? m.Top : m.Right, top = turned ? m.Left : m.Top;
      left += turned ? l.PlotOriginY : l.PlotOriginX;
      bottom += turned ? l.PlotOriginX : l.PlotOriginY;
      double k = (int)l.PaperUnits == 0 ? 25.4 : 1, x = 0, y = 0;
      if (real && l.NumeratorScale > 0 && l.DenominatorScale > 0) k = k * l.NumeratorScale / l.DenominatorScale;
      if (l.PlotType == ACadSharp.Objects.PlotType.Window && l.WindowUpperLeftX > l.WindowLowerLeftX) (x, y) = (l.WindowLowerLeftX, l.WindowLowerLeftY);
      else if (l.PlotType == ACadSharp.Objects.PlotType.DrawingExtents && l.MaxExtents.X > l.MinExtents.X && l.MaxExtents.Y > l.MinExtents.Y && Math.Abs(l.MinExtents.X) < 1e15) {
        (x, y) = (l.MinExtents.X, l.MinExtents.Y);
        if ((int)l.ScaledFit == 0) k = Math.Min((w - left - right) / (l.MaxExtents.X - x), (q - bottom - top) / (l.MaxExtents.Y - y));
      }
      if (!(k > 1e-9) || !double.IsFinite(k)) k = 1;
      // Contents as large as the paper itself (SolidWorks writes these) start at its corner, or the frame would fall off the edge.
      if (real && Math.Abs((l.MaxExtents.X - l.MinExtents.X) * k - w) < 0.5 && Math.Abs((l.MaxExtents.Y - l.MinExtents.Y) * k - q) < 0.5) { left = bottom = 0; (x, y) = (l.MinExtents.X, l.MinExtents.Y); }
      row("P", l.Name, w, q, 5.0, l.PaperSize ?? "", "Colour", k, x - left / k, y - bottom / k);
    }
    row("G", h.ModelSpaceLimitsMin.X, h.ModelSpaceLimitsMin.Y, h.ModelSpaceLimitsMax.X, h.ModelSpaceLimitsMax.Y, h.CurrentMLineStyleName ?? "STANDARD", "");
    double turn(XYZ x) => Math.Abs(x.Y) < 1e-14 && x.X >= 0 ? 0 : Math.Atan2(x.Y, x.X);
    if (h.ModelSpaceOrigin.X != 0 || h.ModelSpaceOrigin.Y != 0 || turn(h.ModelSpaceXAxis) != 0) row("C", h.UcsName ?? "", h.ModelSpaceOrigin.X, h.ModelSpaceOrigin.Y, turn(h.ModelSpaceXAxis));
    foreach (var u in doc.UCSs) row("N", u.Name, u.Origin.X, u.Origin.Y, turn(u.XAxis));
    foreach (var v in doc.Views) {
      // The middle is given in the view's own directions.
      double c = Math.Cos(-v.Angle), s = Math.Sin(-v.Angle);
      row("V", v.Name, "", v.Target.X + v.Center.X * c - v.Center.Y * s, v.Target.Y + v.Center.X * s + v.Center.Y * c, v.Width, v.Height, v.Angle);
    }
    try {
      if (doc.MLineStyles != null) foreach (var m in doc.MLineStyles)
        row("M", m.Name, m.Description ?? "", string.Join(";", m.Elements.Select(e => T.Str(e.Offset) + "," + Ix(e.Color) + "," + Lt(e.LineType))), ((int)m.Flags & 0x110) != 0);
      if (doc.RootDictionary.TryGetEntry<ACadSharp.Objects.CadDictionary>(States, out var st)) foreach (var x in st.OfType<ACadSharp.Objects.XRecord>())
        foreach (var e in x.Entries) if (e.Code == 1 && e.Value is string line) o.Append("Y\t").Append(T.Esc(x.Name)).Append('\t').Append(line.Replace(';', '\t')).Append('\n');
      if (doc.RootDictionary.TryGetEntry<ACadSharp.Objects.XRecord>(Rules, out var ru)) foreach (var e in ru.Entries) if (e.Code == 1 && e.Value is string line) o.Append(line).Append('\n');
    } catch (Exception) { }
    return o.Append(under).Append(body).ToString();
  }
  public const string States = "AKRITI_LAYERSTATES";
  public const string Rules = "AKRITI_CONSTRAINTS";           // rows Q and K as they are, objects by handle
  // Some programs leave "Acad:XRef" as the path of ordinary blocks; only the flags tell a real one.
  public static bool Xref(BlockRecord b) => !string.IsNullOrEmpty(b.BlockEntity?.XRefPath) && (b.Flags & (ACadSharp.Blocks.BlockTypeFlags.XRef | ACadSharp.Blocks.BlockTypeFlags.XRefOverlay)) != 0;
  public static bool Dependent(BlockRecord b) => b.Name.Contains('|');

  public IEnumerable<ACadSharp.Objects.Layout> Layouts() => doc.Layouts.Where(l => l.IsPaperSpace && l.AssociatedBlock != null).OrderBy(l => l.TabOrder);

  static string Arrow(DimensionStyle d) {
    if (d.TickSize > 0) return "Tick";
    string n = (d.SeparateArrowBlocks ? d.DimArrow1 : d.ArrowBlock)?.Name?.ToLowerInvariant() ?? "";
    return n.Contains("tick") || n.Contains("oblique") ? "Tick" : n.Contains("dot") ? "Dot" : n.Contains("open") ? "Open" : n.Contains("none") ? "None" : "Closed";
  }

  public IEnumerable<Entity> Sorted(BlockRecord b) {
    try { if (b.SortEntitiesTable != null) return b.GetSortedEntities().ToList(); } catch (Exception) { }
    return b.Entities;
  }
  // A table that Design Studio saved as one.
  public static TableEntity Cells(Entity e) => e is TableEntity t && t.Block != null && t.Rotation == 0 && t.ExtendedData.TryGet(App, out var x) && x.Records.OfType<ACadSharp.XData.ExtendedDataString>().Any(q => q.Value == "table") ? t : null;
  public List<Rec> Records(BlockRecord b, string space) {
    var list = new List<Rec>();
    int table = 0;
    foreach (var e in Sorted(b))
      if (Cells(e) is { } t) {                             // back to lines and text, tied together
        string g = "Table" + ++table;
        foreach (var part in t.Block.Entities) if (Record(part, space) is { } r) {
          r.F.Remove("h");
          r.Pts(r.V.Select(q => new[] { q[0] + t.InsertPoint.X, q[1] + t.InsertPoint.Y })).Set("gr", g);
          list.Add(r);
        }
      } else if (Record(e, space) is { } r) list.Add(r);
    return list;
  }

  // The outline of a viewport that is no rectangle: another object on the sheet, which is not shown on its own.
  HashSet<Entity> edges;
  public bool IsEdge(Entity e) {
    if (edges == null) {
      edges = new();
      foreach (var l in Layouts()) foreach (var v in l.AssociatedBlock.Entities.OfType<Viewport>()) if (v.Boundary != null) edges.Add(v.Boundary);
    }
    return edges.Contains(e);
  }
  static List<double[]> Edge(Viewport v) {
    if (v.Boundary == null) return null;
    var q = new List<double[]>();
    switch (v.Boundary) {
      case Circle c when c is not Arc: for (int i = 0; i < 96; ++i) q.Add(new[] { c.Center.X + c.Radius * Math.Cos(i * Math.PI / 48), c.Center.Y + c.Radius * Math.Sin(i * Math.PI / 48) }); break;
      case Ellipse c: for (int i = 0; i < 96; ++i) { double t = i * Math.PI / 48, a = Math.Cos(t), b = Math.Sin(t) * c.RadiusRatio; var m = c.MajorAxisEndPoint; q.Add(new[] { c.Center.X + a * m.X - b * m.Y, c.Center.Y + a * m.Y + b * m.X }); } break;
      case Spline c: try { foreach (var p in c.PolygonalVertexes(200)) q.Add(new[] { p.X, p.Y }); } catch (Exception) { return null; } break;
      case LwPolyline p:
        for (int i = 0; i < p.Vertices.Count; ++i) {
          var a = p.Vertices[i]; var b = p.Vertices[(i + 1) % p.Vertices.Count];
          q.Add(new[] { a.Location.X, a.Location.Y });
          if (Math.Abs(a.Bulge) < 1e-9) continue;
          double w = 4 * Math.Atan(a.Bulge), dx = b.Location.X - a.Location.X, dy = b.Location.Y - a.Location.Y, h = (1 - a.Bulge * a.Bulge) / (4 * a.Bulge), cx = a.Location.X + dx / 2 - dy * h, cy = a.Location.Y + dy / 2 + dx * h;
          double a0 = Math.Atan2(a.Location.Y - cy, a.Location.X - cx), r = Math.Sqrt((a.Location.X - cx) * (a.Location.X - cx) + (a.Location.Y - cy) * (a.Location.Y - cy));
          int n = Math.Max(2, (int)Math.Ceiling(Math.Abs(w) / 0.0655));
          for (int k = 1; k < n; ++k) q.Add(new[] { cx + r * Math.Cos(a0 + w * k / n), cy + r * Math.Sin(a0 + w * k / n) });
        }
        break;
      case Polyline2D p: foreach (var a in p.Vertices) q.Add(new[] { a.Location.X, a.Location.Y }); break;
      default: return null;
    }
    if (q.Count > 3 && Math.Abs(q[0][0] - q[^1][0]) + Math.Abs(q[0][1] - q[^1][1]) < 1e-9) q.RemoveAt(q.Count - 1);
    return q;
  }

  // Texts that work themselves out: the wording and the objects they measure are kept as Akriti's own note.
  static void Fields(Entity e, Rec r) {
    if (e is not (TextEntity or MText or Insert) || !e.ExtendedData.TryGet(App, out var x)) return;
    string key = null;
    var text = new StringBuilder();
    var around = new List<string>();
    void done() {
      if (key == null) return;
      if (key == "") r.Set("fd", T.Unesc(text.ToString())); else if (int.TryParse(key, out int n) && n < r.Attribs.Count) r.Attribs[n] = r.Attribs[n].Take(6).Append(T.Unesc(text.ToString())).ToArray();
      text.Clear();
    }
    foreach (var q in x.Records)
      if (q is ACadSharp.XData.ExtendedDataString s) { if (s.Value.StartsWith("FIELD:")) { done(); key = s.Value[6..]; } else if (key != null) text.Append(s.Value); }
      else if (q is ACadSharp.XData.ExtendedDataHandle k && key != null) around.Add("#" + k.Value.ToString("X"));
    done();
    if (around.Count > 0) r.Set("so", string.Join(",", around));
  }

  // How far an object lies above or below the paper. It is drawn flat here; FLATTEN takes this away and the saved file follows.
  static double Height(Entity e) {
    static double Far(params double[] z) { double m = 0; foreach (double d in z) if (double.IsFinite(d) && Math.Abs(d) > Math.Abs(m)) m = d; return Math.Abs(m) < 1e-6 ? 0 : m; }
    return e switch {
      Line l => Far(l.StartPoint.Z, l.EndPoint.Z),
      Point p => Far(p.Location.Z),
      Circle c => Far(c.Center.Z),
      Ellipse c => Far(c.Center.Z, c.MajorAxisEndPoint.Z),
      LwPolyline p => Far(p.Elevation),
      Polyline3D p => Far(p.Vertices.Select(v => v.Location.Z).ToArray()),
      Polyline2D p => Far(p.Elevation),
      Spline s => Far(s.ControlPoints.Select(v => v.Z).Concat(s.FitPoints.Select(v => v.Z)).ToArray()),
      TextEntity t => Far(t.InsertPoint.Z, t.AlignmentPoint.Z),
      MText m => Far(m.InsertPoint.Z),
      Insert i => Far(i.InsertPoint.Z),
      Hatch h => Far(h.Elevation),
      Solid q => Far(q.FirstCorner.Z, q.SecondCorner.Z, q.ThirdCorner.Z, q.FourthCorner.Z),
      Face3D q => Far(q.FirstCorner.Z, q.SecondCorner.Z, q.ThirdCorner.Z, q.FourthCorner.Z),
      XLine x => Far(x.FirstPoint.Z, x.Direction.Z),
      Ray x => Far(x.StartPoint.Z, x.Direction.Z),
      Leader l => Far(l.Vertices.Select(v => v.Z).ToArray()),
      Dimension d => Far(d.DefinitionPoint.Z),
      _ => 0,
    };
  }

  public Rec Record(Entity e, string space) {
    if (space != "" && IsEdge(e)) return null;
    if (e is MText && IsNote(e)) return null;
    if (e.IsInvisible) return null;
    Rec r;
    try { r = Convert(e); } catch (Exception x) { r = null; if (Environment.GetEnvironmentVariable("AKRITI_DWG_TRACE") != null) Console.Error.WriteLine(e.Handle.ToString("X") + " " + x); }
    if (r == null) {
      if (e is not (Viewport or AttributeEntity or Seqend)) { var k = e.GetType().Name; Skipped[k] = Skipped.GetValueOrDefault(k) + 1; }
      return null;
    }
    Fields(e, r);
    r.Set("hz", Height(e));
    r.Set("h", e.Handle.ToString("X"));
    r.Set("sp", space);
    r.Set("la", e.Layer?.Name ?? "0", "0");
    r.Set("co", Ix(e.Color), 256);
    if (e.Color.IsTrueColor) r.Set("tc", Tc(e.Color));
    r.Set("lt", Lt(e.LineType), "ByLayer");
    r.Set("ls", e.LineTypeScale, 1);
    r.Set("lw", (int)e.LineWeight, -1);
    r.Set("tp", Through(e), -1);
    if (groups.TryGetValue(e.Handle, out var g)) r.Set("gr", g);
    return r;
  }

  static int Attach(TextEntity t) {
    int h = (int)t.HorizontalAlignment, v = (int)t.VerticalAlignment;
    if (h is 3 or 5 || (h == 0 && v == 0)) return 0;                       // aligned and fit keep their start point
    if (h == 4) return 5;
    return (v == 3 ? 1 : v == 2 ? 4 : 7) + h;
  }
  static Rec Text(string type, TextEntity t) {
    bool f = Flip(t.Normal);
    int a = Attach(t);
    return new Rec { Type = type }.Pts(new[] { P(a == 0 ? t.InsertPoint : t.AlignmentPoint, f) }).Set("ht", t.Height, 2.5).Set("ro", f ? -t.Rotation : t.Rotation).Set("wf", t.WidthFactor > 0 ? t.WidthFactor : 1, 1).Set("st", t.Style?.Name ?? "Standard", "Standard").Set("at", a, 1);
  }

  Rec Convert(Entity e) {
    switch (e) {
      case TableEntity te: return Block(te, "ACAD_TABLE");
      case PdfUnderlay p when p.Definition is ACadSharp.Objects.PdfUnderlayDefinition d && !string.IsNullOrEmpty(d.File): {
        var r = new Rec { Type = "INSERT" }.Pts(new[] { P(p.InsertPoint) }).Set("bl", PageName(d)).Set("sx", p.XScale, 1).Set("sy", p.YScale, 1).Set("ro", p.Rotation);
        if ((p.Flags.HasFlag(UnderlayDisplayFlags.ClippingOn) || !Coded) && p.ClipBoundaryVertices.Count > 1) {
          var c = p.ClipBoundaryVertices.Select(q => new[] { q.X, q.Y }).ToList();
          if (c.Count == 2) c = new() { c[0], new[] { c[1][0], c[0][1] }, c[1], new[] { c[0][0], c[1][1] } };
          r.Loops.Add(T.Join(c));
        }
        return r;
      }
      case Insert i: return Block(i, "");
      case AttributeDefinition ad: {
        var r = Text("ATTDEF", ad).Set("bl", ad.Prompt ?? "");
        r.Attribs.Add(new[] { ad.Tag ?? "", ad.Value ?? "", "0", "0", "0", "0" });
        return r;
      }
      case AttributeEntity: return null;
      case TextEntity t: return Text("TEXT", t).Set("rw", t.Value ?? "");
      case MText m: {
        double rot = Math.Atan2(m.AlignmentPoint.Y, m.AlignmentPoint.X);
        return new Rec { Type = "MTEXT" }.Pts(new[] { P(m.InsertPoint) }).Set("rw", m.Value ?? "").Set("ht", m.Height, 2.5).Set("ro", rot).Set("bw", m.RectangleWidth).Set("at", (int)m.AttachmentPoint, 1).Set("st", m.Style?.Name ?? "Standard", "Standard");
      }
      case Point p: return new Rec { Type = "POINT" }.Pts(new[] { P(p.Location) });
      case Line l: return Dist(l.StartPoint, l.EndPoint) < 1e-12 ? null : new Rec { Type = "LINE" }.Pts(new[] { P(l.StartPoint), P(l.EndPoint) });
      case XLine x: return new Rec { Type = "XLINE" }.Pts(new[] { P(x.FirstPoint), P(x.FirstPoint + x.Direction) });
      case Ray x: return new Rec { Type = "RAY" }.Pts(new[] { P(x.StartPoint), P(x.StartPoint + x.Direction) });
      case Arc a: {
        bool f = Flip(a.Normal);
        double s = f ? Math.PI - a.EndAngle : a.StartAngle, t = f ? Math.PI - a.StartAngle : a.EndAngle;
        s = Turn(s);
        double w = Turn(t - s);
        if (w < 1e-12) w = 2 * Math.PI;
        return new Rec { Type = "ARC" }.Pts(new[] { P(a.Center, f) }).Set("r", a.Radius).Set("a0", s).Set("a1", s + w, 2 * Math.PI);
      }
      case Circle c: return new Rec { Type = "CIRCLE" }.Pts(new[] { P(c.Center, Flip(c.Normal)) }).Set("r", c.Radius).Set("cl", 1);
      case Ellipse c: {
        bool f = Flip(c.Normal);
        double s = c.StartParameter, t = c.EndParameter;
        if (t <= s + 1e-12) t += 2 * Math.PI;
        if (f) (s, t) = (-t, -s);
        while (s < -1e-12) { s += 2 * Math.PI; t += 2 * Math.PI; }
        bool full = t - s > 2 * Math.PI - 1e-9;
        return new Rec { Type = "ELLIPSE" }.Pts(new[] { P(c.Center) }).Set("mj", T.Join(new[] { P(c.MajorAxisEndPoint) }), "1,0").Set("ra", c.RadiusRatio, 1).Set("a0", full ? 0 : s).Set("a1", full ? 2 * Math.PI : t, 2 * Math.PI).Set("cl", full ? 1 : 0);
      }
      case LwPolyline p: return Poly(p.Vertices.Select(v => new[] { v.Location.X, v.Location.Y, v.Bulge, v.StartWidth != 0 || v.EndWidth != 0 ? v.StartWidth : p.ConstantWidth, v.StartWidth != 0 || v.EndWidth != 0 ? v.EndWidth : p.ConstantWidth }), p.IsClosed, Flip(p.Normal));
      case Polyline2D p: return Poly(p.Vertices.Select(v => new[] { v.Location.X, v.Location.Y, v.Bulge, v.StartWidth, v.EndWidth }), p.IsClosed, Flip(p.Normal));
      case Polyline3D p: return Poly(p.Vertices.Select(v => new[] { v.Location.X, v.Location.Y, 0, 0, 0 }), p.IsClosed, false);
      case Spline s: return Spl(s.ControlPoints.Select(P).ToArray(), s.Knots, s.Weights, s.Degree, s.IsClosed, s.FitPoints.Select(P).ToArray());
      case Solid s: {
        bool f = Flip(s.Normal);
        var v = new List<double[]> { P(s.FirstCorner, f), P(s.SecondCorner, f), P(s.ThirdCorner, f) };
        if (Dist(s.ThirdCorner, s.FourthCorner) > 1e-12) v.Add(P(s.FourthCorner, f));
        return new Rec { Type = "SOLID" }.Pts(v);
      }
      case Face3D s: {
        var v = new List<double[]> { P(s.FirstCorner), P(s.SecondCorner), P(s.ThirdCorner) };
        if (Dist(s.ThirdCorner, s.FourthCorner) > 1e-12) v.Add(P(s.FourthCorner));
        return new Rec { Type = "LWPOLYLINE" }.Pts(v).Set("cl", 1);
      }
      case Hatch h: return Hat(h);
      case Dimension d: return Dim(d);
      case Leader l: {
        if (l.Vertices.Count < 2) return null;
        var q = new Rec { Type = "LEADER" }.Pts(l.Vertices.Select(P)).Set("st", l.Style?.Name ?? "Standard", "Standard");
        if (Note(l) is { } m) return q.Set("ht", m.Height, 2.5).Set("rw", m.Value ?? "");
        return q.Set("ht", l.Style?.TextHeight * Math.Max(l.Style.ScaleFactor, 1e-9) ?? 2.5, 2.5);
      }
      case MultiLeader m: return Multi(m);
      case Wipeout w: {
        // The outline is given in the picture's own axes, from its middle, y down.
        var o = w.InsertPoint; var u = w.UVector; var v = w.VVector;
        var cs = w.ClipBoundaryVertices.ToList();
        if (cs.Count == 2) cs = new() { cs[0], new XY(cs[1].X, cs[0].Y), cs[1], new XY(cs[0].X, cs[1].Y) };
        var q = cs.Select(c => { double x = c.X + 0.5, y = w.Size.Y - (c.Y + 0.5); return new[] { o.X + u.X * x + v.X * y, o.Y + u.Y * x + v.Y * y }; }).ToList();
        while (q.Count > 3 && Math.Abs(q[0][0] - q[^1][0]) + Math.Abs(q[0][1] - q[^1][1]) < 1e-6 * (1 + w.Size.X * (Math.Abs(u.X) + Math.Abs(u.Y)) + Math.Abs(o.X) + Math.Abs(o.Y))) q.RemoveAt(q.Count - 1);
        return q.Count < 3 ? null : new Rec { Type = "WIPEOUT" }.Pts(q);
      }
      case Viewport v: {
        if (v.RepresentsPaper || v.Id == 1 || v.Height <= 0 || v.Width <= 0 || v.ViewHeight <= 0) return null;
        var r = new Rec { Type = "VIEWPORT" }.Pts(new[] { P(v.Center), new[] { v.ViewTarget.X + v.ViewCenter.X, v.ViewTarget.Y + v.ViewCenter.Y } }).Set("sx", v.Width, 1).Set("sy", v.Height, 1).Set("ps", v.Height / v.ViewHeight, 1);
        var fr = v.FrozenLayers?.Where(l => l != null).Select(l => l.Name).ToList();
        if (fr is { Count: > 0 }) r.Set("tx", string.Join("\n", fr));
        if (v.TwistAngle != 0) {
          double c = Math.Cos(-v.TwistAngle), s = Math.Sin(-v.TwistAngle);
          r.Pts(new[] { P(v.Center), new[] { v.ViewTarget.X + v.ViewCenter.X * c - v.ViewCenter.Y * s, v.ViewTarget.Y + v.ViewCenter.X * s + v.ViewCenter.Y * c } }).Set("ro", v.TwistAngle);
        }
        if (v.Status.HasFlag(ViewportStatusFlags.ViewportZoomLocking)) r.Set("cl", 1);
        if (Edge(v) is { Count: > 2 } edge) r.Loops.Add(T.Join(edge.Select(q => new[] { (q[0] - v.Center.X) / v.Width, (q[1] - v.Center.Y) / v.Height })));
        return r;
      }
      case RasterImage im: {
        if (im.Definition == null || im.Size.X <= 0 || im.Size.Y <= 0) return null;
        var o = im.InsertPoint; var u = im.UVector; var w = im.VVector;
        double W = im.Size.X, H = im.Size.Y;
        var r = new Rec { Type = "IMAGE" }.Pts(new[] { P(o), new[] { o.X + u.X * W, o.Y + u.Y * W }, new[] { o.X + w.X * H, o.Y + w.Y * H } }).Set("tx", im.Definition.FileName ?? "");
        var cs = im.ClipBoundaryVertices.ToList();
        if (cs.Count == 2) cs = new() { cs[0], new XY(cs[1].X, cs[0].Y), cs[1], new XY(cs[0].X, cs[1].Y) };
        var q = cs.Select(c => new[] { (c.X + 0.5) / W, 1 - (c.Y + 0.5) / H }).ToList();
        while (q.Count > 3 && Math.Abs(q[0][0] - q[^1][0]) + Math.Abs(q[0][1] - q[^1][1]) < 1e-9) q.RemoveAt(q.Count - 1);
        if (im.ClippingState && q.Count > 2 && q.Any(c => Math.Min(Math.Abs(c[0]), Math.Abs(1 - c[0])) > 1e-6 || Math.Min(Math.Abs(c[1]), Math.Abs(1 - c[1])) > 1e-6)) r.Loops.Add(T.Join(q));
        return r;
      }
    }
    return null;
  }

  static double Dist(XYZ a, XYZ b) => Math.Sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y));
  static double Turn(double a) { a %= 2 * Math.PI; if (a < 0) a += 2 * Math.PI; return a >= 2 * Math.PI - 1e-12 ? 0 : a; }

  static Rec Poly(IEnumerable<double[]> vs, bool closed, bool f) {
    var v = vs.Select(q => new[] { f ? -q[0] : q[0], q[1], f ? -q[2] : q[2], q[3], q[4] }).ToList();
    if (v.Count < 2) return null;
    return new Rec { Type = "LWPOLYLINE" }.Pts(v).Set("cl", closed ? 1 : 0);
  }
  static Rec Spl(double[][] cp, IEnumerable<double> knots, IEnumerable<double> weights, int degree, bool closed, double[][] fit) {
    var k = knots.ToArray();
    var w = weights?.ToArray() ?? Array.Empty<double>();
    var r = new Rec { Type = "SPLINE" };
    if (cp.Length > degree && k.Length == cp.Length + degree + 1) {
      r.Pts(cp).Set("dg", degree, 3);
      r.F["kn"] = string.Join(",", k.Select(T.Str));
      if (w.Length == cp.Length && w.Any(x => Math.Abs(x - w[0]) > 1e-12)) r.F["wo"] = string.Join(",", w.Select(T.Str));
      if (closed) r.Set("cl", 1);
    } else if (fit.Length < 2) return null;
    if (fit.Length > 1) r.F["ft"] = T.Join(fit);
    return r;
  }

  Rec Block(Insert i, string raw) {
    if (i.Block == null) return null;
    bool f = Flip(i.Normal);
    var r = new Rec { Type = "INSERT" }.Pts(new[] { P(i.InsertPoint, f) }).Set("bl", i.Block.Name).Set("sx", f ? -i.XScale : i.XScale, 1).Set("sy", i.YScale, 1).Set("ro", f ? -i.Rotation : i.Rotation).Set("dm", raw);
    if (Filter(i) is { BoundaryPoints.Count: > 1 } sf) {
      // Points in the clip's own directions, back to the block's coordinates.
      var pts = sf.BoundaryPoints.Select(q => new[] { q.X, q.Y }).ToList();
      if (pts.Count == 2) pts = new() { pts[0], new[] { pts[1][0], pts[0][1] }, pts[1], new[] { pts[0][0], pts[1][1] } };
      if (!Matrix4.Inverse(sf.InsertTransform, out var back)) back = Matrix4.Identity;
      var into = sf.InverseInsertTransform;
      if (Plain(into)) {                                   // not given: where the insert is now will do
        var o = i.Block.BlockEntity.BasePoint;
        double c = Math.Cos(i.Rotation), q = Math.Sin(i.Rotation), x0 = i.InsertPoint.X, y0 = i.InsertPoint.Y;
        into = Writer.Mat(c / i.XScale, q / i.XScale, -q / i.YScale, c / i.YScale, o.X - (c * x0 + q * y0) / i.XScale, o.Y - (-q * x0 + c * y0) / i.YScale);
      }
      r.Loops.Add(T.Join(pts.Select(q => { var p = Go(into, Go(back, new XYZ(q[0], q[1], 0))); return new[] { p.X, p.Y }; })));
    }
    foreach (var a in i.Attributes) {
      bool hidden = a.Flags.HasFlag(AttributeFlags.Hidden);
      var t = Text("", a);
      // Attributes are shown from their own start point: move justified ones there.
      r.Attribs.Add(new[] { a.Tag ?? "", a.MText?.PlainText ?? a.Value ?? "", T.Str(f ? -a.InsertPoint.X : a.InsertPoint.X), T.Str(a.InsertPoint.Y), T.Str(hidden ? 0 : a.Height), T.Str(f ? -a.Rotation : a.Rotation) });
    }
    return r;
  }

  public static ACadSharp.Objects.SpatialFilter Filter(Entity e) {
    if (e.XDictionary == null || !e.XDictionary.TryGetEntry<ACadSharp.Objects.CadDictionary>("ACAD_FILTER", out var d)) return null;
    return d.TryGetEntry<ACadSharp.Objects.SpatialFilter>("SPATIAL", out var f) ? f : null;
  }
  static bool Plain(Matrix4 m) { for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) if (m[r, c] != 0 && !(r == c && m[r, c] == 1)) return false; return true; }
  static XYZ Go(Matrix4 m, XYZ p) => new(m[0, 0] * p.X + m[0, 1] * p.Y + m[0, 2] * p.Z + m[0, 3], m[1, 0] * p.X + m[1, 1] * p.Y + m[1, 2] * p.Z + m[1, 3], 0);

  Rec Hat(Hatch h) {
    bool f = Flip(h.Normal);
    var r = new Rec { Type = "HATCH" };
    foreach (var p in h.Paths) {
      var v = Loop(p);
      if (v.Count < 2) continue;
      if (f) foreach (var q in v) { q[0] = -q[0]; q[2] = -q[2]; }
      r.Loops.Add(T.Join(v));
    }
    if (r.Loops.Count == 0) return null;
    string name = h.IsSolid ? "SOLID" : h.Pattern?.Name ?? "SOLID";
    r.Set("pt", name.ToUpperInvariant(), "SOLID").Set("ps", h.PatternScale > 0 ? h.PatternScale : 1, 1).Set("pa", h.PatternAngle);
    if (!h.IsSolid && h.Pattern != null)
      foreach (var l in h.Pattern.Lines) {
        double c = Math.Cos(l.Angle), s = Math.Sin(l.Angle);
        double ox = l.Offset.X, oy = l.Offset.Y;
        var n = new List<double> { l.Angle * 180 / Math.PI, l.BasePoint.X, l.BasePoint.Y, ox * c + oy * s, -ox * s + oy * c };
        n.AddRange(l.DashLengths);
        r.Lines.Add(string.Join(",", n.Select(T.Str)));
      }
    r.F["v"] = "";
    // The objects it follows: Akriti's own note of them, or the file's.
    var around = new List<ulong>();
    XY? seed = null;
    if (h.ExtendedData.TryGet(App, out var x)) {
      foreach (var q in x.Records)
        if (q is ACadSharp.XData.ExtendedDataHandle k) around.Add(k.Value);
        else if (q is ACadSharp.XData.ExtendedDataWorldCoordinate c) seed = new XY(c.Value.X, c.Value.Y);
    } else if (h.IsAssociative && !f) {
      foreach (var p in h.Paths) foreach (var q in p.Entities) if (q != null && !around.Contains(q.Handle)) around.Add(q.Handle);
      if (h.SeedPoints.Count > 0 && (h.SeedPoints[0].X != 0 || h.SeedPoints[0].Y != 0)) seed = h.SeedPoints[0];
    }
    if (around.Count > 0) {
      r.Set("so", string.Join(",", around.Select(q => "#" + q.ToString("X"))));
      if (seed is { } at) r.Set("ft", T.Join(new[] { new[] { at.X, at.Y } }));
    }
    var look = Words(h);
    if (Background(h) is { } bg) look = "Background=" + (bg >> 16 & 255) + "," + (bg >> 8 & 255) + "," + (bg & 255) + (look == "" ? "" : ";" + look);
    r.Set("ov", look);
    if (h.GradientColor is { Enabled: true } g && g.Colors.Count > 0) {
      int rgb(Color c) => c.IsTrueColor ? (c.R << 16) | (c.G << 8) | c.B : Rgb(c);
      int a = rgb(g.Colors[0].Color), b = g.Colors.Count > 1 ? rgb(g.Colors[^1].Color) : 0xFFFFFF;
      r.Set("bl", (string.IsNullOrEmpty(g.Name) ? "LINEAR" : g.Name.ToUpperInvariant()) + "|" + a + "|" + b + "|" + T.Str(g.Shift)).Set("pa", g.Angle);
      if (g.Angle == 0) r.F.Remove("pa");
    }
    return r;
  }
  // Percent, or -1 for what the layer has. Objects coloured by their block come back from a save as 0 without having been told so.
  public static int Through(Entity e) => e.Transparency.IsByLayer || e.Transparency.IsByBlock || (e.Transparency.Value == 0 && e.Color.IsByBlock) ? -1 : Math.Clamp((int)e.Transparency.Value, 0, 90);
  // The colour under the lines, where other programs keep it.
  public const string Under = "HATCHBACKGROUNDCOLOR";
  static int? Background(Hatch h) {
    if (!h.ExtendedData.TryGet(Under, out var x)) return null;
    foreach (var q in x.Records) if (q is ACadSharp.XData.ExtendedDataInteger32 c) {
      uint v = (uint)c.Value;
      return (v >> 24) switch { 0xC2 => (int)(v & 0xFFFFFF), 0xC3 => (v & 0xFF) is var i and > 0 ? Rgb(new Color((short)i)) : null, _ => null };
    }
    return null;
  }
  static int Rgb(Color c) { try { var q = c.GetRgb(); return (q[0] << 16) | (q[1] << 8) | q[2]; } catch (Exception) { return 0xFFFFFF; } }
  // A hatch edge loop as vertices with bulges, whatever way round its arcs are stored.
  static List<double[]> Loop(Hatch.BoundaryPath p) {
    var v = new List<double[]>();
    foreach (var e in p.Edges) {
      List<double[]> s = new();
      switch (e) {
        case Hatch.BoundaryPath.Polyline q: foreach (var k in q.Vertices) v.Add(new[] { k.X, k.Y, k.Z }); return v;
        case Hatch.BoundaryPath.Line l: s.Add(new[] { l.Start.X, l.Start.Y, 0.0 }); s.Add(new[] { l.End.X, l.End.Y, 0.0 }); break;
        case Hatch.BoundaryPath.Arc a: {
          double x0 = a.StartAngle, w = Turn(a.EndAngle - a.StartAngle);
          if (w < 1e-9) w = 2 * Math.PI;
          List<double[]> arc(double st, double sw) {
            int n = sw * sw > Math.PI * Math.PI * 0.99 ? 2 : 1;
            var o = new List<double[]>();
            for (int i = 0; i <= n; ++i) o.Add(new[] { a.Center.X + a.Radius * Math.Cos(st + sw * i / n), a.Center.Y + a.Radius * Math.Sin(st + sw * i / n), i < n ? Math.Tan(sw / n / 4) : 0 });
            return o;
          }
          s = arc(x0, w);
          if (!a.CounterClockWise) {
            // Clockwise arcs count their angles the other way.
            var m = arc(-x0, -w);
            if (v.Count == 0 || Gap(v, m) <= Gap(v, s) + 1e-9) s = m;
          }
          break;
        }
        case Hatch.BoundaryPath.Ellipse q: {
          double sw = Turn(q.EndAngle - q.StartAngle), dir = q.CounterClockWise ? 1 : -1;
          if (sw < 1e-9) sw = 2 * Math.PI;
          var (mx, my) = (q.MajorAxisEndPoint.X, q.MajorAxisEndPoint.Y);
          for (int i = 0; i <= 64; ++i) { double a = dir * (q.StartAngle + sw * i / 64), c = Math.Cos(a), k = Math.Sin(a) * q.RadiusRatio; s.Add(new[] { q.Center.X + mx * c - my * k, q.Center.Y + my * c + mx * k, 0.0 }); }
          break;
        }
        case Hatch.BoundaryPath.Spline q: s = Curve(q); break;
      }
      if (s.Count < 2) continue;
      if (v.Count > 0) {
        double g = Gap(v, s);
        var b = Enumerable.Reverse(s).ToList();
        if (Gap(v, b) < g - 1e-9) {
          for (int i = 0; i + 1 < b.Count; ++i) b[i][2] = -s[s.Count - 2 - i][2];
          b = Enumerable.Range(0, s.Count).Select(i => new[] { s[s.Count - 1 - i][0], s[s.Count - 1 - i][1], i + 1 < s.Count ? b[i][2] : 0 }).ToList();
          s = b;
        }
        if (Gap(v, s) < 1e-6 * (1 + Math.Abs(s[0][0]) + Math.Abs(s[0][1]))) { v[^1][2] = s[0][2]; s.RemoveAt(0); }
      }
      v.AddRange(s);
    }
    if (v.Count > 2 && Math.Abs(v[0][0] - v[^1][0]) + Math.Abs(v[0][1] - v[^1][1]) < 1e-6 * (1 + Math.Abs(v[0][0]) + Math.Abs(v[0][1]))) v.RemoveAt(v.Count - 1);
    return v;
  }
  // Points along a B-spline edge, a few to each span.
  static List<double[]> Curve(Hatch.BoundaryPath.Spline q) {
    var o = new List<double[]>();
    int p = q.Degree, n = q.ControlPoints.Count;
    var k = q.Knots;
    if (p < 1 || n <= p || k.Count < n + p + 1) return q.FitPoints.Select(f => new[] { f.X, f.Y, 0.0 }).ToList();
    var w = q.IsRational ? q.ControlPoints.Select(c => c.Z != 0 ? c.Z : 1).ToArray() : Enumerable.Repeat(1.0, n).ToArray();
    int each = Math.Max(3, Math.Min(12, 600 / Math.Max(1, n - p)));
    for (int s = p; s < n; ++s) {
      if (k[s + 1] - k[s] < 1e-12) continue;
      for (int i = o.Count == 0 ? 0 : 1; i <= each; ++i) {
        double t = k[s] + (k[s + 1] - k[s]) * i / each;
        var d = Enumerable.Range(0, p + 1).Select(j => { var c = q.ControlPoints[j + s - p]; double z = w[j + s - p]; return new[] { c.X * z, c.Y * z, z }; }).ToArray();
        for (int r = 1; r <= p; ++r) for (int j = p; j >= r; --j) {
          double u = k[j + 1 + s - r] - k[j + s - p], a = u > 0 ? (t - k[j + s - p]) / u : 0;
          d[j] = new[] { d[j - 1][0] * (1 - a) + d[j][0] * a, d[j - 1][1] * (1 - a) + d[j][1] * a, d[j - 1][2] * (1 - a) + d[j][2] * a };
        }
        o.Add(new[] { d[p][0] / d[p][2], d[p][1] / d[p][2], 0.0 });
      }
    }
    return o;
  }
  static double Gap(List<double[]> v, List<double[]> s) => Math.Abs(v[^1][0] - s[0][0]) + Math.Abs(v[^1][1] - s[0][1]);

  // What Akriti knows about a dimension and other programs only see in its picture: where its lines are broken, and a jogged radius.
  public const string App = "AKRITI";
  // Settings DWG has no number for, as one or more strings after "LOOK".
  public static string Words(CadObject d) {
    if (!d.ExtendedData.TryGet(App, out var x)) return "";
    var o = new StringBuilder();
    bool on = false;
    foreach (var r in x.Records) if (r is ACadSharp.XData.ExtendedDataString s) { if (on && s.Value is not ("BREAKS" or "JOG")) o.Append(s.Value); else on = s.Value == "LOOK"; }
    return o.ToString();
  }
  static List<double[]> Extra(Dimension d, string what) {
    var o = new List<double[]>();
    if (!d.ExtendedData.TryGet(App, out var x)) return o;
    bool on = false;
    foreach (var r in x.Records) {
      if (r is ACadSharp.XData.ExtendedDataString s) on = s.Value == what;
      else if (on && r is ACadSharp.XData.ExtendedDataWorldCoordinate c) o.Add(new[] { c.Value.X, c.Value.Y });
    }
    return o;
  }
  Rec Dim(Dimension d) {
    var r = Dim0(d);
    if (r == null) return r;
    if (Extra(d, "BREAKS") is { Count: > 1 } b) r.Set("ft", T.Join(b));
    if (d is DimensionRadius && Extra(d, "JOG") is { Count: 2 } j) r.Pts(r.V.Concat(j)).Set("dm", "Jogged");
    if (d is DimensionOrdinate && Math.Abs(d.HorizontalDirection) > 1e-12) r.Set("ro", -d.HorizontalDirection);
    return r;
  }
  Rec Dim0(Dimension d) {
    var r = new Rec { Type = "DIMENSION" }.Set("st", d.Style?.Name ?? "Standard", "Standard").Set("oc", OwnCodes(d)).Set("ov", Words(d)).Set("rw", d.Text ?? "").Set("bl", d.Block?.Name ?? "");
    var tx = d.IsTextUserDefinedLocation ? new[] { P(d.TextMiddlePoint) } : Array.Empty<double[]>();
    switch (d) {
      case DimensionLinear a: return r.Pts(new[] { P(a.FirstPoint), P(a.SecondPoint), P(a.DefinitionPoint) }.Concat(tx)).Set("ro", a.Rotation).Set("dm", "Linear");
      case DimensionAligned a: return r.Pts(new[] { P(a.FirstPoint), P(a.SecondPoint), P(a.DefinitionPoint) }.Concat(tx)).Set("dm", "Aligned");
      case DimensionRadius a: return r.Pts(new[] { P(a.DefinitionPoint), P(a.AngleVertex), P(a.TextMiddlePoint) }).Set("dm", "Radius");
      case DimensionDiameter a: { var c = new[] { (a.DefinitionPoint.X + a.AngleVertex.X) / 2, (a.DefinitionPoint.Y + a.AngleVertex.Y) / 2 }; return r.Pts(new[] { c, P(a.AngleVertex), P(a.TextMiddlePoint) }).Set("dm", "Diameter"); }
      case DimensionAngular3Pt a: return r.Pts(new[] { P(a.AngleVertex), P(a.FirstPoint), P(a.SecondPoint), P(a.DefinitionPoint) }).Set("dm", "Angular");
      case DimensionAngular2Line a: {
        // Two lines: they meet at the vertex.
        double x1 = a.FirstPoint.X, y1 = a.FirstPoint.Y, x2 = a.SecondPoint.X, y2 = a.SecondPoint.Y, x3 = a.AngleVertex.X, y3 = a.AngleVertex.Y, x4 = a.DefinitionPoint.X, y4 = a.DefinitionPoint.Y;
        double q = (x1 - x2) * (y3 - y4) - (y1 - y2) * (x3 - x4);
        if (Math.Abs(q) < 1e-12) return null;
        double m = x1 * y2 - y1 * x2, n = x3 * y4 - y3 * x4;
        var c = new[] { (m * (x3 - x4) - (x1 - x2) * n) / q, (m * (y3 - y4) - (y1 - y2) * n) / q };
        // Of the four corners, the one its arc is in: legs that point the other way are turned round.
        double ux = x2 - x1, uy = y2 - y1, wx = x4 - x3, wy = y4 - y3, k = ux * wy - uy * wx, ax = a.DimensionArc.X - c[0], ay = a.DimensionArc.Y - c[1];
        double[] leg(double qx, double qy, double rx, double ry, double dx, double dy, double side) {
          if (side < 0) { dx = -dx; dy = -dy; }
          double d1 = (qx - c[0]) * dx + (qy - c[1]) * dy, d2 = (rx - c[0]) * dx + (ry - c[1]) * dy, l = Math.Sqrt(dx * dx + dy * dy);
          return Math.Max(d1, d2) <= 1e-9 * l * l ? new[] { c[0] + dx / l * 1e-3, c[1] + dy / l * 1e-3 } : d1 > d2 ? new[] { qx, qy } : new[] { rx, ry };
        }
        var p1 = leg(x1, y1, x2, y2, ux, uy, (ax * wy - ay * wx) / k);
        var p2 = leg(x3, y3, x4, y4, wx, wy, (ux * ay - uy * ax) / k);
        return r.Pts(new[] { c, p1, p2, P(a.DimensionArc) }).Set("dm", "Angular");
      }
      case DimensionOrdinate a: return r.Pts(new[] { P(a.FeatureLocation), P(a.LeaderEndpoint), P(a.DefinitionPoint) }).Set("dm", "Ordinate");
    }
    return null;
  }

  // The places of each line of a multileader, arrow first, up to where its text begins.
  public static List<(MultiLeaderObjectContextData.LeaderRoot root, MultiLeaderObjectContextData.LeaderLine line, List<double[]> v)> Paths(MultiLeader m) {
    var all = new List<(MultiLeaderObjectContextData.LeaderRoot, MultiLeaderObjectContextData.LeaderLine, List<double[]>)>();
    if (m.ContextData is { } c) foreach (var root in c.LeaderRoots) foreach (var line in root.Lines) {
      var v = line.Points.Select(P).ToList();
      if (v.Count == 0) continue;
      v.Add(P(root.ConnectionPoint));
      if (root.LandingDistance > 0) v.Add(new[] { root.ConnectionPoint.X + root.Direction.X * root.LandingDistance, root.ConnectionPoint.Y + root.Direction.Y * root.LandingDistance });
      all.Add((root, line, v));
    }
    return all;
  }
  Rec Multi(MultiLeader m) {
    var paths = Paths(m);
    if (paths.Count == 0) return null;
    var c = m.ContextData;
    var r = new Rec { Type = "LEADER" }.Pts(paths[0].v).Set("rw", c.HasTextContents ? c.TextLabel ?? "" : "").Set("ht", c.TextHeight > 0 ? c.TextHeight : 2.5, 2.5).Set("dm", "MULTILEADER");
    foreach (var p in paths.Skip(1)) r.Loops.Add(T.Join(p.v));
    return r;
  }

  // The note at the end of a leader that Design Studio drew: one object there, two in the file.
  Dictionary<Entity, Leader> notes;
  public static MText Note(Leader l) {
    if (l.Document == null || l.Vertices.Count == 0 || !l.ExtendedData.TryGet(App, out var x) || !x.Records.OfType<ACadSharp.XData.ExtendedDataString>().Any(q => q.Value == "note")) return null;
    if (x.Records.OfType<ACadSharp.XData.ExtendedDataHandle>().FirstOrDefault() is not { } h || !l.Document.TryGetCadObject(h.Value, out MText m)) return null;
    // Taken away from its leader in another program, it is a text of its own.
    var end = l.Vertices[^1];
    return Math.Abs(m.InsertPoint.X - end.X) + Math.Abs(m.InsertPoint.Y - end.Y) <= m.Height ? m : null;
  }
  bool IsNote(Entity e) {
    if (notes == null) {
      notes = new();
      foreach (var b in doc.BlockRecords) foreach (var l in b.Entities.OfType<Leader>()) if (Note(l) is { } m) notes[m] = l;
    }
    return notes.ContainsKey(e);
  }
}

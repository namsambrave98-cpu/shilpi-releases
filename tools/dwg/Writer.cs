// .akd records to DWG or DXF objects.
using ACadSharp;
using ACadSharp.Entities;
using ACadSharp.IO;
using ACadSharp.Objects;
using ACadSharp.Tables;
using ACadSharp.Types.Units;
using CSMath;
using System.Text;

namespace AkritiDwg;

sealed class Writer {
  readonly Sheet s;
  readonly CadDocument doc;
  readonly StringBuilder remarks;
  readonly Dictionary<string, List<Entity>> groups = new();
  int failed;

  public Writer(Sheet sheet, string original, StringBuilder r) {
    s = sheet;
    remarks = r;
    doc = original != null && File.Exists(original) ? Program.Load(original) : new CadDocument();
  }

  static XYZ P(double[] p) => new(p[0], p.Length > 1 ? p[1] : 0, 0);
  static XY P2(double[] p) => new(p[0], p.Length > 1 ? p[1] : 0);
  static Color Col(int i, string tc) {
    if (!string.IsNullOrEmpty(tc) && tc != "-") { int v = (int)T.Num(tc); return new Color((byte)(v >> 16), (byte)(v >> 8), (byte)v); }
    return i == 256 ? Color.ByLayer : i == 0 ? Color.ByBlock : new Color((short)i);
  }
  static bool Is(string a, string b) => string.Equals(a, b, StringComparison.OrdinalIgnoreCase);
  static bool B(string v) => v == "1";
  static LineWeightType Lw(double v) => Enum.IsDefined(typeof(LineWeightType), (short)v) ? (LineWeightType)(short)v : LineWeightType.Default;
  LineType Lt(string n) => doc.LineTypes.TryGetValue(n, out var l) ? l : doc.LineTypes["ByLayer"];
  TextStyle Ts(string n) => doc.TextStyles.TryGetValue(n, out var l) ? l : doc.TextStyles["Standard"];
  DimensionStyle Ds(string n) {
    if (doc.DimensionStyles.TryGetValue(n, out var l)) return l;
    var d = s.D.FirstOrDefault(x => Is(x[0], n));
    return d != null ? Style(d) : doc.DimensionStyles["Standard"];
  }
  Layer La(string n) => doc.Layers.TryGetValue(n, out var l) ? l : doc.Layers["0"];

  bool dxf;
  public void Save(string path) {
    dxf = path.EndsWith(".dxf", StringComparison.OrdinalIgnoreCase);
    Tables();
    Blocks();
    Space(doc.ModelSpace, s.E.Where(e => e.Space == "").ToList(), "");
    Layouts();
    Groups();
    Purge();
    if (failed > 0) remarks.AppendLine($"{failed} object(s) could not be written.");
    doc.Header.Version = ACadVersion.AC1032;             // the 2018 format: the one other programs accept from this library
    if (dxf) { using var w = new DxfWriter(path, doc, false); w.Write(); } else { using var w = new DwgWriter(path, doc); w.Write(); }
  }

  void Tables() {
    foreach (var l in s.T) {
      if (Is(l[0], "Continuous") || Is(l[0], "ByLayer") || Is(l[0], "ByBlock") || l[0] == "") continue;
      if (doc.LineTypes.Contains(l[0])) continue;                                     // line types from the file stay as they are
      if (!Used(l[0])) continue;
      var t = new LineType(l[0]) { Description = l.Length > 2 ? l[2] : "" };
      if (l[1] != "") foreach (var d in l[1].Split(',')) t.AddSegment(new LineType.Segment { Length = T.Num(d) });
      doc.LineTypes.Add(t);
    }
    var before = new Reader(doc);
    foreach (var l in s.L) {
      if (!doc.Layers.TryGetValue(l[0], out var y)) { y = new Layer(l[0]); doc.Layers.Add(y); }
      var c = Col((int)T.Num(l[1]), l[2]);
      if (Reader.Ix(y.Color) != Reader.Ix(c) || Reader.Tc(y.Color) != Reader.Tc(c)) y.Color = c;
      if (!Is(Reader.Lt(y.LineType), l[3])) y.LineType = Lt(l[3]);
      if ((int)y.LineWeight != (int)T.Num(l[4])) y.LineWeight = Lw(T.Num(l[4]));
      y.IsOn = B(l[5]);
      y.Flags = (y.Flags & ~(LayerFlags.Frozen | LayerFlags.Locked)) | (B(l[6]) ? LayerFlags.Frozen : 0) | (B(l[7]) ? LayerFlags.Locked : 0);
      if (!Is(l[0], "Defpoints")) y.PlotFlag = B(l[8]);
    }
    foreach (var t in s.S) {
      if (!doc.TextStyles.TryGetValue(t[0], out var y)) { y = new TextStyle(t[0]); doc.TextStyles.Add(y); }
      string now = string.IsNullOrEmpty(y.Filename) ? "txt.shx" : y.Filename;
      if (!Is(now, t[1])) y.Filename = Path.HasExtension(t[1]) ? t[1] : t[1] + ".ttf";
      y.Height = T.Num(t[2]);
      y.Width = T.Num(t[3]) > 0 ? T.Num(t[3]) : 1;
      y.ObliqueAngle = T.Num(t[4]);
    }
    foreach (var d in s.D) if (!d[0].Contains(Reader.Own)) Style(d);     // a dimension's own settings only become a style when a new one uses them
    Settings();
  }
  DimensionStyle Style(string[] d) {
      bool fresh = !doc.DimensionStyles.TryGetValue(d[0], out var y);
      if (fresh) { y = new DimensionStyle(d[0]); doc.DimensionStyles.Add(y); }
      void num(double now, string v, Action<double> set) { if (Math.Abs(now - T.Num(v)) > 1e-9) set(T.Num(v)); }
      if (!Is(y.Style?.Name, d[1])) y.Style = Ts(d[1]);
      num(y.ScaleFactor, d[2], v => y.ScaleFactor = v);
      num(y.ArrowSize, d[3], v => y.ArrowSize = v);
      num(y.TextHeight, d[4], v => y.TextHeight = v);
      num(y.DimensionLineGap, d[5], v => y.DimensionLineGap = v);
      num(y.ExtensionLineOffset, d[6], v => y.ExtensionLineOffset = v);
      num(y.ExtensionLineExtension, d[7], v => y.ExtensionLineExtension = v);
      num(y.LinearScaleFactor, d[8], v => y.LinearScaleFactor = v);
      num(y.DimensionLineIncrement, d[9], v => y.DimensionLineIncrement = v);
      num((int)y.LinearUnitFormat, d[10], v => y.LinearUnitFormat = (LinearUnitFormat)(short)v);
      num(y.DecimalPlaces, d[11], v => y.DecimalPlaces = (short)v);
      if ((y.Prefix ?? "") != d[12]) y.Prefix = d[12];
      if ((y.Suffix ?? "") != d[13]) y.Suffix = d[13];
      if (fresh || d[14] == "Tick" != y.TickSize > 0) y.TickSize = d[14] == "Tick" ? (y.TickSize > 0 ? y.TickSize : y.ArrowSize * 0.5) : 0;
      bool above = (int)y.TextVerticalAlignment != 0;
      if (above != B(d[15])) y.TextVerticalAlignment = B(d[15]) ? DimensionTextVerticalAlignment.Above : DimensionTextVerticalAlignment.Centered;
      if (y.TextInsideHorizontal == B(d[16])) y.TextInsideHorizontal = y.TextOutsideHorizontal = !B(d[16]);
      bool zeros = ((int)y.ZeroHandling & 8) == 0;
      if (zeros != B(d[17])) y.ZeroHandling = (ZeroHandling)(B(d[17]) ? (int)y.ZeroHandling & ~8 : (int)y.ZeroHandling | 8);
      return y;
  }
  void Settings() {
    var u = s.U;
    if (u.Length > 16) {
      var h = doc.Header;
      h.LinearUnitFormat = (LinearUnitFormat)(short)T.Num(u[0]);
      h.LinearUnitPrecision = (short)T.Num(u[1]);
      h.AngularUnit = (AngularUnitFormat)(short)T.Num(u[2]);
      h.AngularUnitPrecision = (short)T.Num(u[3]);
      if (Enum.TryParse<UnitsType>(u[4], true, out var iu)) h.InsUnits = iu;
      h.LineTypeScale = T.Num(u[5]);
      h.TextHeightDefault = T.Num(u[6]);
      h.PointDisplayMode = (short)T.Num(u[7]);
      h.PointDisplaySize = T.Num(u[8]);
      try { h.CurrentLayerName = La(u[9]).Name; h.CurrentTextStyleName = Ts(u[10]).Name; h.CurrentDimensionStyleName = Ds(u[11]).Name; h.CurrentLineTypeName = Lt(u[14]).Name; } catch (Exception) { }
      h.CurrentEntityColor = Col((int)T.Num(u[12]), u[13]);
      Reader.SetWeight(h, (int)T.Num(u[15]), !dxf);
      h.CurrentEntityLinetypeScale = T.Num(u[16]) > 0 ? T.Num(u[16]) : 1;
    }
  }
  bool Used(string lt) => s.L.Any(l => Is(l[3], lt)) || s.E.Any(e => Is(e.S("lt"), lt)) || s.B.Any(b => b.es.Any(e => Is(e.S("lt"), lt))) || (s.U.Length > 14 && Is(s.U[14], lt));

  void Blocks() {
    // All names first: blocks may hold other blocks.
    foreach (var (h, es) in s.B) if (h[0].StartsWith("*Dnew")) pictures[h[0]] = es;
    foreach (var (h, _) in s.B) if (!doc.BlockRecords.Contains(h[0]) && !h[0].StartsWith("*D", StringComparison.OrdinalIgnoreCase)) doc.BlockRecords.Add(new BlockRecord(h[0]));
    foreach (var (h, es) in s.B) {
      if (!doc.BlockRecords.TryGetValue(h[0], out var b)) continue;
      if (b.Name.StartsWith("*D", StringComparison.OrdinalIgnoreCase)) continue;        // pictures of dimensions belong to the dimensions
      var at = new XYZ(T.Num(h[1]), T.Num(h[2]), b.BlockEntity.BasePoint.Z);
      if (Math.Abs(at.X - b.BlockEntity.BasePoint.X) + Math.Abs(at.Y - b.BlockEntity.BasePoint.Y) > 1e-9) b.BlockEntity.BasePoint = at;
      if (h.Length > 3 && h[3] != (b.BlockEntity.Comments ?? "")) b.BlockEntity.Comments = h[3];
      Space(b, es, "");
    }
  }

  // Makes a space hold exactly the records given: unchanged objects stay, changed ones are replaced.
  void Space(BlockRecord b, List<Rec> want, string name) {
    var reader = new Reader(doc);
    var have = new Dictionary<string, (Entity e, Rec r)>();
    foreach (var e in b.Entities.ToList()) if (reader.Record(e, name) is { } r) have[r.Handle] = (e, r);
    var keep = new HashSet<string>();
    var order = new List<Entity>();
    foreach (var w in want) {
      Entity e = null;
      if (w.Handle != "" && have.TryGetValue(w.Handle, out var old) && keep.Add(w.Handle)) {
        if (old.r.Same(w)) e = old.e;
        else {
          try { e = Make(w, old.e); } catch (Exception) { e = null; }
          if (e == null) { ++failed; e = old.e; }
          else if (e != old.e) { b.Entities.Remove(old.e); Put(b, e); }
        }
      } else {
        try { e = Make(w, null); } catch (Exception) { e = null; }
        if (e == null) { ++failed; continue; }
        Put(b, e);
      }
      order.Add(e);
      if (w.S("gr") != "" && !w.S("gr").StartsWith("*refedit")) (groups.TryGetValue(w.S("gr"), out var g) ? g : groups[w.S("gr")] = new()).Add(e);
      foreach (var extra in pending) { Put(b, extra); }
      pending.Clear();
    }
    foreach (var (h, (e, _)) in have) if (!keep.Contains(h)) b.Entities.Remove(e);
    // Draw order: only written when it differs from the order in the file.
    var natural = b.Entities.Select((e, i) => (e, i)).ToDictionary(x => x.e, x => x.i);
    bool sorted = true;
    for (int i = 1; i < order.Count && sorted; ++i) sorted = natural[order[i]] > natural[order[i - 1]];
    if (b.SortEntitiesTable != null || !sorted) {
      try {
        var t = b.SortEntitiesTable ?? b.CreateSortEntitiesTable();
        t.Clear();
        if (!sorted) {
          var hs = order.Select(e => e.Handle).OrderBy(x => x).ToList();
          for (int i = 0; i < order.Count; ++i) t.Add(order[i], hs[i]);
        }
      } catch (Exception) { }
    }
  }
  static void Put(BlockRecord b, Entity e) => b.Entities.Add(e);
  // Akriti draws its own dimensions; other programs show this picture of them.
  readonly Dictionary<string, List<Rec>> pictures = new();
  int picture;
  BlockRecord Picture(string name, char kind) {
    if (!pictures.TryGetValue(name, out var es)) return null;
    string n;
    do n = "*" + kind + ++picture; while (doc.BlockRecords.Contains(n));
    var b = new BlockRecord(n) { Flags = ACadSharp.Blocks.BlockTypeFlags.Anonymous };
    doc.BlockRecords.Add(b);
    foreach (var r in es) if (Make(r, null) is { } e) b.Entities.Add(e);
    return b;
  }
  readonly List<Entity> pending = new();

  void Props(Entity e, Rec r) {
    e.Layer = La(r.S("la", "0"));
    e.Color = Col(r.I("co", 256), r.S("tc"));
    e.LineType = Lt(r.S("lt", "ByLayer"));
    e.LineTypeScale = r.N("ls", 1);
    e.LineWeight = Lw(r.N("lw", -1));
  }

  Entity Make(Rec r, Entity old) {
    // Only the layer, colour or line type changed: the object itself stays.
    if (old != null) {
      var now = new Reader(doc).Record(old, r.Space);
      if (now != null) {
        var a = new Rec { Type = r.Type, F = new(r.F), Loops = r.Loops, Lines = r.Lines, Attribs = r.Attribs };
        foreach (var k in new[] { "la", "co", "tc", "lt", "ls", "lw" }) { a.F.Remove(k); if (now.F.TryGetValue(k, out var v)) a.F[k] = v; }
        if (now.Same(a)) { Props(old, r); return old; }
        old.GetType().GetProperty("Normal")?.SetValue(old, XYZ.AxisZ);
      }
    }
    var e = Shape(r, old);
    if (e != null) Props(e, r);
    return e;
  }

  static void Place(TextEntity t, Rec r) {
    int a = r.I("at", 1);
    t.Height = Math.Max(1e-9, r.N("ht", 2.5));
    t.Rotation = r.N("ro");
    t.WidthFactor = r.N("wf", 1);
    t.InsertPoint = P(r.V[0]);
    if (a > 0) {
      int h = (a - 1) % 3, v = (a - 1) / 3;
      t.HorizontalAlignment = (TextHorizontalAlignment)h;
      t.VerticalAlignment = v == 0 ? TextVerticalAlignmentType.Top : v == 1 ? TextVerticalAlignmentType.Middle : TextVerticalAlignmentType.Baseline;
      t.AlignmentPoint = P(r.V[0]);
      // A rough start point for programs that do not work it out from the alignment.
      double w = t.Value.Length * t.Height * 0.8 * t.WidthFactor * h / 2, d = v == 0 ? t.Height : v == 1 ? t.Height / 2 : 0, c = Math.Cos(t.Rotation), q = Math.Sin(t.Rotation);
      t.InsertPoint = new XYZ(r.V[0][0] - w * c + d * q, r.V[0][1] - w * q - d * c, 0);
      if (h == 0 && v == 2) { t.HorizontalAlignment = TextHorizontalAlignment.Left; t.VerticalAlignment = TextVerticalAlignmentType.Baseline; }
    }
  }

  Entity Shape(Rec r, Entity old) {
    var v = r.V;
    switch (r.Type) {
      case "POINT": { var e = old as Point ?? new Point(); e.Location = P(v[0]); return e; }
      case "LINE": { var e = old as Line ?? new Line(); e.StartPoint = P(v[0]); e.EndPoint = P(v[1]); return e; }
      case "XLINE": return new XLine { FirstPoint = P(v[0]), Direction = Unit(v[0], v[1]) };
      case "RAY": return new Ray { StartPoint = P(v[0]), Direction = Unit(v[0], v[1]) };
      case "CIRCLE": { var e = old is Circle and not Arc ? (Circle)old : new Circle(); e.Center = P(v[0]); e.Radius = r.N("r"); return e; }
      case "ARC": { var e = old as Arc ?? new Arc(); e.Center = P(v[0]); e.Radius = r.N("r"); e.StartAngle = r.N("a0"); e.EndAngle = r.N("a1", 2 * Math.PI) % (2 * Math.PI); return e; }
      case "ELLIPSE": { var m = T.Verts(r.S("mj", "1,0"))[0]; return new Ellipse { Center = P(v[0]), MajorAxisEndPoint = P(m), RadiusRatio = r.N("ra", 1), StartParameter = r.N("a0"), EndParameter = r.N("a1", 2 * Math.PI) }; }
      case "LWPOLYLINE": {
        var p = old as LwPolyline ?? new LwPolyline();
        p.IsClosed = r.I("cl") != 0;
        p.ConstantWidth = 0;
        p.Vertices.Clear();
        foreach (var q in v) p.Vertices.Add(new LwPolyline.Vertex(P2(q)) { Bulge = q.Length > 2 ? q[2] : 0, StartWidth = q.Length > 4 ? q[3] : 0, EndWidth = q.Length > 4 ? q[4] : 0 });
        return p;
      }
      case "SPLINE": {
        var p = new Spline { Degree = r.I("dg", 3) };
        p.ControlPoints.AddRange(v.Select(P));
        p.Knots.AddRange(r.S("kn").Split(',').Select(T.Num));
        if (r.S("wo") != "") p.Weights.AddRange(r.S("wo").Split(',').Select(T.Num));
        if (r.S("ft") != "") p.FitPoints.AddRange(T.Verts(r.S("ft")).Select(P));
        if (r.I("cl") != 0) p.IsClosed = true;
        return p;
      }
      case "SOLID": return new Solid { FirstCorner = P(v[0]), SecondCorner = P(v[1]), ThirdCorner = P(v[2]), FourthCorner = P(v.Length > 3 ? v[3] : v[2]) };
      case "WIPEOUT": {
        double x0 = v.Min(q => q[0]), x1 = v.Max(q => q[0]), y0 = v.Min(q => q[1]), y1 = v.Max(q => q[1]), k = Math.Max(Math.Max(x1 - x0, y1 - y0), 1e-9);
        var w = new Wipeout { InsertPoint = new XYZ(x0, y0, 0), UVector = new XYZ(k, 0, 0), VVector = new XYZ(0, k, 0), Size = new XY(1, 1), ClippingState = true, ShowImage = true };
        w.ClipBoundaryVertices.Clear();
        foreach (var q in v.Append(v[0])) w.ClipBoundaryVertices.Add(new XY((q[0] - x0) / k - 0.5, 0.5 - (q[1] - y0) / k));
        return w;
      }
      case "TEXT": { var t = old as TextEntity ?? new TextEntity(); if (old == null) t.ObliqueAngle = Ts(r.S("st", "Standard")).ObliqueAngle; t.Value = r.S("rw", r.S("tx")); t.Style = Ts(r.S("st", "Standard")); Place(t, r); return t; }
      case "ATTDEF": {
        var t = new AttributeDefinition { Value = r.Attribs.Count > 0 ? r.Attribs[0][1] : "", Tag = r.Attribs.Count > 0 ? r.Attribs[0][0] : "TAG", Prompt = r.S("bl"), Style = Ts(r.S("st", "Standard")) };
        Place(t, r);
        return t;
      }
      case "MTEXT": {
        var t = old as MText ?? new MText();
        t.Value = r.S("rw", r.S("tx"));
        t.InsertPoint = P(v[0]);
        t.Height = Math.Max(1e-9, r.N("ht", 2.5));
        t.RectangleWidth = r.N("bw");
        t.AttachmentPoint = (AttachmentPointType)Math.Clamp(r.I("at", 1), 1, 9);
        t.Style = Ts(r.S("st", "Standard"));
        t.AlignmentPoint = new XYZ(Math.Cos(r.N("ro")), Math.Sin(r.N("ro")), 0);
        return t;
      }
      case "INSERT": {
        if (!doc.BlockRecords.TryGetValue(r.S("bl"), out var b)) return null;
        var i = old is Insert k && k.GetType() == typeof(Insert) && k.Block == b ? k : new Insert(b);
        i.InsertPoint = P(v[0]);
        i.XScale = r.N("sx", 1);
        i.YScale = r.N("sy", 1);
        i.ZScale = Math.Abs(r.N("sx", 1));
        i.Rotation = r.N("ro");
        var earlier = i.Attributes.ToList();
        var fresh = new List<AttributeEntity>();
        foreach (var a in r.Attribs) {
          var def = b.Entities.OfType<AttributeDefinition>().FirstOrDefault(d => Is(d.Tag, a[0]));
          var was = earlier.FirstOrDefault(d => Is(d.Tag, a[0]));
          double h = T.Num(a[4]);
          var t = new AttributeEntity { Tag = a[0], Value = a[1], InsertPoint = new XYZ(T.Num(a[2]), T.Num(a[3]), 0), Height = h > 0 ? h : was?.Height ?? def?.Height ?? 2.5, Rotation = T.Num(a[5]), Style = def?.Style ?? Ts("Standard"), WidthFactor = def?.WidthFactor ?? 1 };
          if (h <= 0) t.Flags |= AttributeFlags.Hidden;
          t.Layer = def?.Layer != null ? La(def.Layer.Name) : La(r.S("la", "0"));
          fresh.Add(t);
        }
        i.Attributes.Clear();
        foreach (var t in fresh) i.Attributes.Add(t);
        return i;
      }
      case "HATCH": return Hat(r, old as Hatch);
      case "DIMENSION": return Dim(r, old as Dimension);
      case "LEADER": {
        var l = new Leader { Style = Ds(r.S("st", "Standard")), ArrowHeadEnabled = true, PathType = LeaderPathType.StraightLineSegments };
        l.Vertices.AddRange(v.Select(P));
        string text = r.S("rw", r.S("tx"));
        if (text != "") {
          var e = P(v[^1]);
          bool right = v.Length < 2 || v[^1][0] >= v[^2][0];
          double h = r.N("ht", 2.5);
          var m = new MText { Value = text, InsertPoint = new XYZ(e.X + (right ? h / 2 : -h / 2), e.Y, 0), Height = h, AttachmentPoint = right ? AttachmentPointType.MiddleLeft : AttachmentPointType.MiddleRight, Style = Ds(r.S("st", "Standard")).Style ?? Ts("Standard") };
          Props(m, r);
          pending.Add(m);
        }
        return l;
      }
      case "VIEWPORT": {
        var p = old as Viewport ?? new Viewport();
        double k = r.N("ps", 1);
        if (p.Id < 2) p.StatusFlags(true);
        p.Center = P(v[0]);
        p.Width = r.N("sx", 1);
        p.Height = r.N("sy", 1);
        p.ViewHeight = p.Height / k;
        p.ViewCenter = new XY(v[1][0] - p.ViewTarget.X, v[1][1] - p.ViewTarget.Y);
        return p;
      }
    }
    return null;
  }
  static XYZ Unit(double[] a, double[] b) { double x = b[0] - a[0], y = b[1] - a[1], l = Math.Sqrt(x * x + y * y); return l > 0 ? new XYZ(x / l, y / l, 0) : new XYZ(1, 0, 0); }

  static Hatch Hat(Rec r, Hatch old) {
    bool solid = Is(r.S("pt", "SOLID"), "SOLID") && r.Lines.Count == 0;
    var h = new Hatch { IsSolid = solid, PatternType = HatchPatternType.PatternFill, Style = HatchStyleType.Normal, PatternScale = r.N("ps", 1), PatternAngle = r.N("pa") };
    var p = new HatchPattern(solid ? "SOLID" : r.S("pt"));
    foreach (var l in r.Lines) {
      var n = l.Split(',').Select(T.Num).ToArray();
      double a = n[0] * Math.PI / 180, c = Math.Cos(a), s = Math.Sin(a);
      p.Lines.Add(new HatchPattern.Line { Angle = a, BasePoint = new XY(n[1], n[2]), Offset = new XY(n[3] * c - n[4] * s, n[3] * s + n[4] * c), DashLengths = n.Skip(5).ToList() });
    }
    h.Pattern = p;
    if (old != null) {                                    // keeps its gradient and colours
      old.IsSolid = solid;
      old.PatternScale = h.PatternScale;
      old.PatternAngle = h.PatternAngle;
      if (!(solid && Is(old.Pattern?.Name, "SOLID"))) old.Pattern = p;
      old.IsAssociative = false;
      old.Paths.Clear();
      h = old;
    }
    foreach (var l in r.Loops) {
      var path = new Hatch.BoundaryPath();
      var v = T.Verts(l);
      path.Edges.Add(new Hatch.BoundaryPath.Polyline(v.Select(q => new XYZ(q[0], q[1], q.Length > 2 ? q[2] : 0)), true));
      path.Flags = BoundaryPathFlags.Polyline | (h.Paths.Count == 0 ? BoundaryPathFlags.External : BoundaryPathFlags.Default);
      h.Paths.Add(path);
    }
    return h.Paths.Count > 0 ? h : null;
  }

  Entity Dim(Rec r, Dimension old) {
    var v = r.V;
    Dimension d;
    XYZ? text = null;
    switch (r.S("dm")) {
      case "Linear": case "Aligned": {
        double a = r.S("dm") == "Linear" ? r.N("ro") : Math.Atan2(v[1][1] - v[0][1], v[1][0] - v[0][0]);
        double nx = -Math.Sin(a), ny = Math.Cos(a), t = (v[2][0] - v[1][0]) * nx + (v[2][1] - v[1][1]) * ny;
        var on = new XYZ(v[1][0] + nx * t, v[1][1] + ny * t, 0);                       // on the dimension line, over the second point
        if (r.S("dm") == "Linear") { var l = old as DimensionLinear ?? new DimensionLinear(); l.Rotation = a; d = l; }
        else d = old is DimensionAligned and not DimensionLinear ? old : new DimensionAligned();
        var q = (DimensionAligned)d;
        q.FirstPoint = P(v[0]);
        q.SecondPoint = P(v[1]);
        q.DefinitionPoint = on;
        if (v.Length > 3) text = P(v[3]);
        break;
      }
      case "Radius": { var k = old as DimensionRadius ?? new DimensionRadius(); k.DefinitionPoint = P(v[0]); k.AngleVertex = P(v[1]); d = k; } text = P(v[2]); break;
      case "Diameter": { var k = old as DimensionDiameter ?? new DimensionDiameter(); k.DefinitionPoint = new XYZ(2 * v[0][0] - v[1][0], 2 * v[0][1] - v[1][1], 0); k.AngleVertex = P(v[1]); d = k; } text = P(v[2]); break;
      case "Angular": { var k = old as DimensionAngular3Pt ?? new DimensionAngular3Pt(); k.AngleVertex = P(v[0]); k.FirstPoint = P(v[1]); k.SecondPoint = P(v[2]); k.DefinitionPoint = P(v[3]); d = k; } break;
      case "Ordinate": { var k = old as DimensionOrdinate ?? new DimensionOrdinate(); k.FeatureLocation = P(v[0]); k.LeaderEndpoint = P(v[1]); k.DefinitionPoint = P(v[2]); k.IsOrdinateTypeX = Math.Abs(v[1][0] - v[0][0]) < Math.Abs(v[1][1] - v[0][1]); d = k; } break;
      default: {
        // Arc length: kept as its picture, since the library cannot write that kind.
        var pic = Picture(r.S("bl"), 'U');
        return pic == null ? null : new Insert(pic);
      }
    }
    if (d != old || !r.S("st").Contains(Reader.Own)) d.Style = Ds(r.S("st", "Standard"));
    if (Picture(r.S("bl"), 'D') is { } b) d.Block = b;
    d.Text = r.S("rw", r.S("tx"));
    if (text is { } m) { d.TextMiddlePoint = m; d.IsTextUserDefinedLocation = true; }
    else {
      d.IsTextUserDefinedLocation = false;
      if (r.S("bl") is var q && pictures.TryGetValue(q, out var es) && es.FirstOrDefault(x => x.Type == "MTEXT") is { } t) d.TextMiddlePoint = P(t.V[0]);
    }
    d.AttachmentPoint = AttachmentPointType.MiddleCenter;
    return d;
  }

  void Layouts() {
    var have = new Reader(doc).Layouts().ToList();
    var names = s.P.Select(p => p[0]).ToList();
    foreach (var l in have) if (!names.Any(n => Is(n, l.Name)) && names.Count > 0) try { doc.Layouts.Remove(l.Name, out _); } catch (Exception) { }
    int tab = 1;
    foreach (var p in s.P) {
      var l = new Reader(doc).Layouts().FirstOrDefault(x => Is(x.Name, p[0]));
      var es = s.E.Where(e => e.Space == p[0]).ToList();
      double w = T.Num(p[1]), h = T.Num(p[2]);
      if (l == null) {
        try { l = new Layout(p[0]); doc.Layouts.Add(l); } catch (Exception) { ++failed; continue; }
        l.PaperUnits = PlotPaperUnits.Millimeters;
        l.PaperSize = p[4];
        l.PaperWidth = w;
        l.PaperHeight = h;
      } else {
        bool turned = ((int)l.PaperRotation & 1) == 1;
        double ow = turned ? l.PaperHeight : l.PaperWidth, oh = turned ? l.PaperWidth : l.PaperHeight;
        if (Math.Abs(ow - w) + Math.Abs(oh - h) > 1e-6 && !(ow < 10 && w == 420)) { l.PaperWidth = turned ? h : w; l.PaperHeight = turned ? w : h; l.PaperSize = p[4]; }
      }
      l.TabOrder = tab++;
      Space(l.AssociatedBlock, es, p[0]);
    }
  }

  void Groups() {
    try {
      if (doc.Groups == null) return;
      var old = doc.Groups.ToDictionary(g => g.Name ?? "", g => g);
      foreach (var (n, es) in groups) {
        if (old.TryGetValue(n, out var g)) {
          foreach (var e in es) if (!g.Entities.Contains(e)) g.Add(e);
        } else if (es.Count > 1) {
          var q = new Group(n.StartsWith('*') ? n : new string(n.Select(c => char.IsLetterOrDigit(c) || c is '_' or '-' or '$' ? c : '_').ToArray()));
          doc.Groups.Add(q);
          q.AddRange(es);
        }
      }
    } catch (Exception) { }
  }

  // Layers, blocks and styles deleted in Akriti go, unless something kept still uses them.
  void Purge() {
    var used = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "0", "Defpoints" };
    var blocks = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
    foreach (var b in doc.BlockRecords) foreach (var e in b.Entities) {
      if (e.Layer != null) used.Add(e.Layer.Name);
      if (e is Insert i && i.Block != null) { blocks.Add(i.Block.Name); foreach (var a in i.Attributes) if (a.Layer != null) used.Add(a.Layer.Name); }
      if (e is Dimension d && d.Block != null) blocks.Add(d.Block.Name);
      if (e is Viewport v && v.FrozenLayers != null) foreach (var l in v.FrozenLayers) if (l != null) used.Add(l.Name);
    }
    var layers = s.L.Select(l => l[0]).ToHashSet(StringComparer.OrdinalIgnoreCase);
    foreach (var l in doc.Layers.ToList()) if (!layers.Contains(l.Name) && !used.Contains(l.Name)) try { doc.Layers.Remove(l.Name); } catch (Exception) { }
    var names = s.B.Select(b => b.head[0]).ToHashSet(StringComparer.OrdinalIgnoreCase);
    foreach (var b in doc.BlockRecords.ToList())
      if (!names.Contains(b.Name) && !blocks.Contains(b.Name) && b.Layout == null && !b.Name.StartsWith('*') && !b.Name.StartsWith('_')) try { doc.BlockRecords.Remove(b.Name); } catch (Exception) { }
  }
}

static class Ext {
  public static void StatusFlags(this Viewport v, bool on) { if (on) v.Status |= ViewportStatusFlags.CurrentlyAlwaysEnabled; }
}

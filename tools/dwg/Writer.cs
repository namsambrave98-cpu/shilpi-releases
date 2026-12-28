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
  readonly bool fresh;                                     // no file it came from

  public Writer(Sheet sheet, string original, StringBuilder r) {
    s = sheet;
    remarks = r;
    fresh = original == null || !File.Exists(original);
    doc = fresh ? new CadDocument() : Program.Load(original);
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

  public static Matrix4 Mat(double a, double b, double c, double d, double x, double y) => new() { [0, 0] = a, [0, 1] = b, [0, 3] = x, [1, 0] = c, [1, 1] = d, [1, 3] = y, [2, 2] = 1, [3, 3] = 1 };

  bool dxf;
  public void Save(string path) {
    dxf = path.EndsWith(".dxf", StringComparison.OrdinalIgnoreCase);
    Tables();
    Blocks();
    Space(doc.ModelSpace, s.E.Where(e => e.Space == "").ToList(), "");
    Layouts();
    Follow();
    Clips();
    Groups();
    Notes();
    Purge();
    View();
    if (failed > 0) remarks.AppendLine($"{failed} object(s) could not be written.");
    doc.Header.Version = ACadVersion.AC1032;             // the 2018 format: the one other programs accept from this library
    if (dxf) { using var w = new DxfWriter(path, doc, false); w.Write(); } else { using var w = new DwgWriter(path, doc); w.Write(); }
  }

  // What a drafting program looks at when it opens the file: the settings that new dimensions take, which way
  // angles turn, where the drawing is, and the views of its sheets. The library leaves these at 0 or at its own.
  // What to look for comes from CADCraft's list of files that other programs refused (docs/gaps.md there).
  void View() {
    var h = doc.Header;
    if (doc.DimensionStyles.TryGetValue(h.CurrentDimensionStyleName ?? "Standard", out var d))
      foreach (var to in h.GetType().GetProperties()) {
        if (!to.Name.StartsWith("Dimension") || !to.CanWrite) continue;
        var from = typeof(DimensionStyle).GetProperty(to.Name["Dimension".Length..]) ?? typeof(DimensionStyle).GetProperty(to.Name);
        if (from == null || from.PropertyType != to.PropertyType) continue;
        try { to.SetValue(h, from.GetValue(d)); } catch (Exception) { }
      }
    foreach (var l in doc.Layouts) if (l.AssociatedBlock != null && l.IsPaperSpace) {
      var first = l.AssociatedBlock.Entities.OfType<Viewport>().OrderBy(v => v.Id).FirstOrDefault();
      foreach (var v in l.AssociatedBlock.Entities.OfType<Viewport>()) {
        if (v.LensLength == 0) { v.LensLength = 50; v.CircleZoomPercent = 1000; v.MajorGridLineFrequency = 5; v.GridSpacing = v.SnapSpacing = new XY(10, 10); }
        if (v != first || v.ViewHeight > 0) continue;       // the sheet itself
        double w = l.PaperWidth > 0 ? l.PaperWidth : 420, k = l.PaperHeight > 0 ? l.PaperHeight : 297;
        if (((int)l.PaperRotation & 1) == 1) (w, k) = (k, w);
        v.Center = new XYZ(w / 2, k / 2, 0);
        v.Width = w * 1.1;
        v.Height = k * 1.1;
        v.ViewCenter = new XY(w / 2, k / 2);
        v.ViewHeight = v.Height;
        v.Status |= ViewportStatusFlags.CurrentlyAlwaysEnabled;
        l.MaxLimits = new XY(w, k);
        l.MaxExtents = new XYZ(w, k, 0);
      }
    }
    // An empty text in a cell comes out of the library with a wrong length, and the whole table is lost on the next open.
    foreach (var b in doc.BlockRecords) foreach (var t in b.Entities.OfType<TableEntity>()) foreach (var r in t.Rows) foreach (var c in r.Cells)
      foreach (var k in c.Contents.Where(k => k.ContentType == TableEntity.TableCellContentType.Value && k.CadValue is { Value: null or "" }).ToList()) c.Contents.Remove(k);
    if (!fresh) return;
    h.AngularDirection = AngularDirection.CounterClockWise;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    foreach (var e in doc.ModelSpace.Entities) {
      if (e is XLine or Ray or Viewport) continue;
      try {
        var b = e.GetBoundingBox();
        if (!double.IsFinite(b.Min.X + b.Min.Y + b.Max.X + b.Max.Y) || b.Max.X < b.Min.X) continue;
        (x0, y0, x1, y1) = (Math.Min(x0, b.Min.X), Math.Min(y0, b.Min.Y), Math.Max(x1, b.Max.X), Math.Max(y1, b.Max.Y));
      } catch (Exception) { }
    }
    if (x1 < x0 || y1 < y0) (x0, y0, x1, y1) = (0, 0, h.ModelSpaceLimitsMax.X, h.ModelSpaceLimitsMax.Y);
    else { h.ModelSpaceExtMin = new XYZ(x0, y0, 0); h.ModelSpaceExtMax = new XYZ(x1, y1, 0); }
    if (doc.VPorts.TryGetValue("*Active", out var vp)) {
      const double aspect = 1.8;
      vp.AspectRatio = aspect;
      vp.Center = new XY((x0 + x1) / 2, (y0 + y1) / 2);
      vp.ViewHeight = Math.Max(Math.Max(y1 - y0, (x1 - x0) / aspect) * 1.1, 1e-3);
      if (vp.LensLength == 0) vp.LensLength = 50;
    }
  }

  void Tables() {
    foreach (var l in s.T) {
      if (l[0].Contains('|') || Is(l[0], "Continuous") || Is(l[0], "ByLayer") || Is(l[0], "ByBlock") || l[0] == "") continue;
      if (doc.LineTypes.Contains(l[0])) continue;                                     // line types from the file stay as they are
      if (!Used(l[0])) continue;
      var t = new LineType(l[0]) { Description = l.Length > 2 ? l[2] : "" };
      if (l[1] != "") foreach (var d in l[1].Split(',')) t.AddSegment(new LineType.Segment { Length = T.Num(d) });
      doc.LineTypes.Add(t);
    }
    var before = new Reader(doc);
    foreach (var l in s.L) {
      if (l[0].Contains('|') && !doc.Layers.Contains(l[0])) continue;                 // from an attached drawing: comes back with it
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
      if (t[0].Contains('|')) continue;
      if (!doc.TextStyles.TryGetValue(t[0], out var y)) { y = new TextStyle(t[0]); doc.TextStyles.Add(y); }
      string now = string.IsNullOrEmpty(y.Filename) ? "txt.shx" : y.Filename;
      if (!Is(now, t[1])) y.Filename = Path.HasExtension(t[1]) ? t[1] : t[1] + ".ttf";
      y.Height = T.Num(t[2]);
      y.Width = T.Num(t[3]) > 0 ? T.Num(t[3]) : 1;
      y.ObliqueAngle = T.Num(t[4]);
    }
    foreach (var d in s.D) if (!d[0].Contains(Reader.Own) && !d[0].Contains('|')) Style(d);     // a dimension's own settings only become a style when a new one uses them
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
      if (d.Length > 18 && d[18] != "") Codes.Apply(doc, y, Codes.Read(d[18]));
      Look(y, d.Length > 19 ? d[19] : "");
      return y;
  }
  // Settings DWG has no number for travel along as text; other programs pass them by.
  static void Look(CadObject o, string words) {
    if (Reader.Words(o) == words) return;
    var l = new List<ACadSharp.XData.ExtendedDataRecord>();
    if (words != "") {
      l.Add(new ACadSharp.XData.ExtendedDataString("LOOK"));
      for (int i = 0; i < words.Length; i += 200) l.Add(new ACadSharp.XData.ExtendedDataString(words.Substring(i, Math.Min(200, words.Length - i))));
    }
    if (o.ExtendedData.TryGet(Reader.App, out var had)) { had.Records.Clear(); had.Records.AddRange(l); }
    else if (l.Count > 0) o.ExtendedData.Add(Reader.App, new ACadSharp.XData.ExtendedData(l));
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
    Extras();
  }
  // Limits, coordinate systems, named views, double line styles, layer states: only what changed is touched.
  void Extras() {
    var now = new Dictionary<string, List<string>>();
    foreach (var line in new Reader(doc).Everything().Split('\n')) { int t = line.IndexOf('\t'); if (t == 1 && "GCNVMY".Contains(line[0])) (now.TryGetValue(line[..1], out var l) ? l : now[line[..1]] = new()).Add(line); }
    bool same(string tag, List<string[]> want) => (now.GetValueOrDefault(tag) ?? new()).SequenceEqual(want.Select(w => tag + "\t" + string.Join("\t", w.Select(T.Esc))));
    var h = doc.Header;
    if (!same("G", s.G) && s.G.Count > 0) {
      var g = s.G[0];
      h.ModelSpaceLimitsMin = new XY(T.Num(g[0]), T.Num(g[1]));
      h.ModelSpaceLimitsMax = new XY(T.Num(g[2]), T.Num(g[3]));
      if (s.M.Any(m => Is(m[0], g[4]))) try { h.CurrentMLineStyleName = g[4]; } catch (Exception) { }
    }
    if (!same("C", s.C)) {
      double x = 0, y = 0, a = 0;
      if (s.C.Count > 0) (x, y, a) = (T.Num(s.C[0][1]), T.Num(s.C[0][2]), T.Num(s.C[0][3]));
      h.ModelSpaceOrigin = new XYZ(x, y, 0);
      h.ModelSpaceXAxis = new XYZ(Math.Cos(a), Math.Sin(a), 0);
      h.ModelSpaceYAxis = new XYZ(-Math.Sin(a), Math.Cos(a), 0);
      if (doc.VPorts.TryGetValue("*Active", out var vp)) { vp.Origin = h.ModelSpaceOrigin; vp.XAxis = h.ModelSpaceXAxis; vp.YAxis = h.ModelSpaceYAxis; }
    }
    if (!same("N", s.N)) {
      foreach (var u in doc.UCSs.ToList()) if (!s.N.Any(n => Is(n[0], u.Name))) doc.UCSs.Remove(u.Name);
      foreach (var n in s.N) {
        if (!doc.UCSs.TryGetValue(n[0], out var u)) { u = new UCS(n[0]); doc.UCSs.Add(u); }
        double a = T.Num(n[3]);
        u.Origin = new XYZ(T.Num(n[1]), T.Num(n[2]), 0);
        u.XAxis = new XYZ(Math.Cos(a), Math.Sin(a), 0);
        u.YAxis = new XYZ(-Math.Sin(a), Math.Cos(a), 0);
      }
    }
    if (!same("V", s.V)) {
      foreach (var v in doc.Views.ToList()) if (!s.V.Any(n => Is(n[0], v.Name))) doc.Views.Remove(v.Name);
      foreach (var n in s.V) {
        if (n[1] != "") continue;                          // views of a sheet stay in Akriti
        if (!doc.Views.TryGetValue(n[0], out var v)) { v = new View(n[0]) { Direction = XYZ.AxisZ, LensLength = 50 }; doc.Views.Add(v); }
        double a = T.Num(n[6]), x = T.Num(n[2]), y = T.Num(n[3]), c = Math.Cos(a), k = Math.Sin(a);
        v.Target = XYZ.Zero;
        v.Center = new XY(x * c - y * k, x * k + y * c);
        v.Width = T.Num(n[4]);
        v.Height = T.Num(n[5]);
        v.Angle = a;
      }
    }
    if (!same("M", s.M)) try {
      foreach (var m in s.M) {
        if (doc.MLineStyles.TryGet(m[0], out var had)) { if (now.GetValueOrDefault("M")?.Contains("M\t" + string.Join("\t", m.Select(T.Esc))) == true || Is(m[0], "STANDARD")) continue; doc.MLineStyles.Remove(had.Name, out _); }
        var y = new MLineStyle(m[0]) { Description = m[1], StartAngle = Math.PI / 2, EndAngle = Math.PI / 2, Flags = m.Length > 3 && B(m[3]) ? (MLineStyleFlags)0x110 : 0 };
        foreach (var q in m[2].Split(';')) { var f = q.Split(','); y.AddElement(new MLineStyle.Element { Offset = T.Num(f[0]), Color = Col((int)T.Num(f[1]), ""), LineType = Lt(f[2]) }); }
        doc.MLineStyles.Add(y);
      }
    } catch (Exception) { }
    if (!same("Y", s.Y)) try {
      doc.RootDictionary.Remove(Reader.States);
      if (s.Y.Count > 0) {
        var d = new CadDictionary(Reader.States);
        doc.RootDictionary.Add(Reader.States, d);
        foreach (var g in s.Y.GroupBy(y => y[0])) { var x = new XRecord(g.Key); foreach (var y in g) x.CreateEntry(1, string.Join(";", y.Skip(1))); d.Add(g.Key, x); }
      }
    } catch (Exception) { }
  }
  bool Used(string lt) => s.L.Any(l => Is(l[3], lt)) || s.E.Any(e => Is(e.S("lt"), lt)) || s.B.Any(b => b.es.Any(e => Is(e.S("lt"), lt))) || (s.U.Length > 14 && Is(s.U[14], lt));

  void Blocks() {
    // All names first: blocks may hold other blocks.
    foreach (var (h, es) in s.B) if (h[0].StartsWith("*Dnew")) pictures[h[0]] = es;
    static string path(string[] h) => h.Length > 4 ? h[4] : "";
    // Pages of PDFs aren't blocks in a DWG but objects of their own.
    foreach (var (h, _) in s.B) if (Reader.PdfPath(path(h)) is { } pdf) pages[h[0]] = pdf;
    foreach (var (h, _) in s.B) if (!pages.ContainsKey(h[0]) && !doc.BlockRecords.Contains(h[0]) && !h[0].StartsWith("*D", StringComparison.OrdinalIgnoreCase)) doc.BlockRecords.Add(path(h) != "" ? new BlockRecord(h[0], path(h), h.Length > 5 && B(h[5])) : new BlockRecord(h[0]));
    foreach (var (h, es) in s.B) {
      if (pages.ContainsKey(h[0]) || !doc.BlockRecords.TryGetValue(h[0], out var b)) continue;
      if (b.Name.StartsWith("*D", StringComparison.OrdinalIgnoreCase)) continue;        // pictures of dimensions belong to the dimensions
      if (path(h) != "") {
        if (b.BlockEntity.XRefPath != path(h)) b.BlockEntity.XRefPath = path(h);
        if (h.Length > 6 && b.IsUnloaded != B(h[6])) b.IsUnloaded = B(h[6]);
        continue;
      }
      if (Reader.Xref(b)) { b.BlockEntity.XRefPath = ""; b.Flags &= ~(ACadSharp.Blocks.BlockTypeFlags.XRef | ACadSharp.Blocks.BlockTypeFlags.XRefOverlay | ACadSharp.Blocks.BlockTypeFlags.XRefResolved); }   // bound
      var at = new XYZ(T.Num(h[1]), T.Num(h[2]), b.BlockEntity.BasePoint.Z);
      if (Math.Abs(at.X - b.BlockEntity.BasePoint.X) + Math.Abs(at.Y - b.BlockEntity.BasePoint.Y) > 1e-9) b.BlockEntity.BasePoint = at;
      if (h.Length > 3 && h[3] != (b.BlockEntity.Comments ?? "")) b.BlockEntity.Comments = h[3];
      Space(b, es, "");
    }
  }

  readonly Dictionary<string, (string file, string page)> pages = new(StringComparer.OrdinalIgnoreCase);
  Entity Page(Rec r, PdfUnderlay old, (string file, string page) at) {
    var def = old?.Definition as ACadSharp.Objects.PdfUnderlayDefinition;
    if (def == null || !Is(def.File, at.file) || (def.Page ?? "1") != at.page) {
      old = null;
      def = doc.PdfDefinitions?.FirstOrDefault(d => Is(d.File, at.file) && (d.Page ?? "1") == at.page) ?? new ACadSharp.Objects.PdfUnderlayDefinition { File = at.file, Page = at.page, Name = r.S("bl") };
    }
    var e = old ?? new PdfUnderlay(def) { Flags = UnderlayDisplayFlags.ShowUnderlay | UnderlayDisplayFlags.AdjustForBackground, Contrast = 100, Fade = 0 };
    var v = r.V;
    e.InsertPoint = P(v[0]);
    e.XScale = r.N("sx", 1);
    e.YScale = r.N("sy", 1);
    e.ZScale = Math.Abs(r.N("sx", 1));
    e.Rotation = r.N("ro");
    e.ClipBoundaryVertices.Clear();
    e.Flags &= ~UnderlayDisplayFlags.ClippingOn;
    if (r.Loops.Count > 0) { foreach (var q in T.Verts(r.Loops[0])) e.ClipBoundaryVertices.Add(new XY(q[0], q[1])); e.Flags |= UnderlayDisplayFlags.ClippingOn; }
    return e;
  }

  // Makes a space hold exactly the records given: unchanged objects stay, changed ones are replaced.
  readonly List<Entity> dropped = new();                   // outlines of viewports that went away
  void Space(BlockRecord b, List<Rec> want, string name) {
    foreach (var e in b.Entities.Where(e => Reader.Cells(e) != null).ToList()) { var cache = ((TableEntity)e).Block; b.Entities.Remove(e); try { doc.BlockRecords.Remove(cache.Name); } catch (Exception) { } }
    var tables = s.U.Length > 18 && s.U[18] == "1" ? want.Where(r => r.S("gr").StartsWith("Table") && r.S("gr").Skip(5).All(char.IsDigit)).GroupBy(r => r.S("gr")).ToDictionary(g => g.Key, g => g.ToList()) : new();
    var reader = new Reader(doc);
    var have = new Dictionary<string, (Entity e, Rec r)>();
    foreach (var e in b.Entities.ToList()) if (reader.Record(e, name) is { } r) have[r.Handle] = (e, r);
    var keep = new HashSet<string>();
    var order = new List<Entity>();
    foreach (var w in want) {
      Entity e = null;
      if (tables.TryGetValue(w.S("gr"), out var parts)) {
        if (parts == null) continue;
        TableEntity t = null;
        try { t = Table(parts); } catch (Exception) { }
        if (t == null) tables.Remove(w.S("gr"));           // not rows and columns any more: it stays lines and text
        else { tables[w.S("gr")] = null; Put(b, t); order.Add(t); continue; }
      }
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
      made[w] = e;
      if (w.Handle != "") byHandle[w.Handle] = e;
      if (e is TextEntity or MText or Insert && (w.S("fd") != "" || w.Attribs.Any(a => a.Length > 6 && a[6] != "") || e.ExtendedData.TryGet(Reader.App, out _))) fielded.Add((e, w));
      if (e is Hatch hat) { have.TryGetValue(w.Handle, out var was); hatches.Add((hat, w, was.r?.S("so") ?? "", was.r?.S("ft") ?? "")); }
      if (w.S("gr") != "" && !w.S("gr").StartsWith("*refedit")) (groups.TryGetValue(w.S("gr"), out var g) ? g : groups[w.S("gr")] = new()).Add(e);
      foreach (var extra in pending) { Put(b, extra); }
      pending.Clear();
    }
    foreach (var (h, (e, _)) in have) if (!keep.Contains(h)) {
      if (e is Viewport { Boundary: { } edge }) dropped.Add(edge);
      if (e is Leader gone && Reader.Note(gone) is { } note) dropped.Add(note);
      b.Entities.Remove(e);
    }
    foreach (var e in dropped) try { b.Entities.Remove(e); } catch (Exception) { }
    dropped.Clear();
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

  readonly Dictionary<Rec, Entity> made = new();
  readonly Dictionary<string, Entity> byHandle = new(StringComparer.OrdinalIgnoreCase);
  readonly List<(Hatch h, Rec want, string so, string ft)> hatches = new();
  // Notes on each hatch which objects it follows. Once everything is in place, since a hatch lies behind them.
  readonly List<(Entity e, Rec want)> fielded = new();
  void Fields() {
    foreach (var (e, w) in fielded) {
      var own = new List<ACadSharp.XData.ExtendedDataRecord>();
      void say(string key, string text) {
        own.Add(new ACadSharp.XData.ExtendedDataString("FIELD:" + key));
        for (int i = 0; i < text.Length; i += 200) own.Add(new ACadSharp.XData.ExtendedDataString(text.Substring(i, Math.Min(200, text.Length - i))));
      }
      if (w.S("fd") != "") say("", T.Esc(w.S("fd")));
      for (int i = 0; i < w.Attribs.Count; ++i) if (w.Attribs[i].Length > 6 && w.Attribs[i][6] != "") say(i.ToString(), T.Esc(w.Attribs[i][6]));
      if (own.Count > 0) foreach (var q in w.S("so").Split(',', StringSplitOptions.RemoveEmptyEntries)) {
        Entity o = null;
        if (q[0] == '#') byHandle.TryGetValue(q[1..], out o);
        else if (int.TryParse(q, out int n) && n >= 0 && n < s.E.Count) made.TryGetValue(s.E[n], out o);
        if (o != null) own.Add(new ACadSharp.XData.ExtendedDataHandle(o.Handle));
      }
      if (e.ExtendedData.TryGet(Reader.App, out var had)) { had.Records.Clear(); had.Records.AddRange(own); }
      else if (own.Count > 0) e.ExtendedData.Add(Reader.App, new ACadSharp.XData.ExtendedData(own));
    }
  }
  void Rules() {
    try {
      doc.RootDictionary.Remove(Reader.Rules);
      if (s.Q.Count + s.K.Count == 0) return;
      var x = new XRecord(Reader.Rules);
      foreach (var q in s.Q) x.CreateEntry(1, "Q\t" + string.Join('\t', q.Select(T.Esc)));
      foreach (var k in s.K) {
        if (k.Length < 7) continue;
        var at = k[6].Split(';', StringSplitOptions.RemoveEmptyEntries).Select(r => {
          int d = r.LastIndexOf(':');
          Entity e = null;
          if (d > 0 && r[0] == '#') byHandle.TryGetValue(r[1..d], out e);
          else if (d > 0 && int.TryParse(r[..d], out int n) && n >= 0 && n < s.E.Count) made.TryGetValue(s.E[n], out e);
          return e == null ? null : "#" + e.Handle.ToString("X") + r[d..];
        }).ToList();
        if (at.Contains(null)) continue;
        x.CreateEntry(1, "K\t" + string.Join('\t', k.Select((v, i) => T.Esc(i == 6 ? string.Join(';', at) : v))));
      }
      doc.RootDictionary.Add(Reader.Rules, x);
    } catch (Exception) { }
  }
  void Follow() {
    Fields();
    Rules();
    foreach (var (h, w, so, ft) in hatches) {
      string want = w.S("so");
      bool same = Islands(w.S("ov")) == Reader.Words(h);
      if (same && (want == "" || want == "-" && so == "")) continue;       // nothing said about it
      if (same && want == so && (so == "" || w.S("ft") == ft && (h.IsAssociative || h.ExtendedData.TryGet(Reader.App, out _)))) continue;
      var own = new List<ACadSharp.XData.ExtendedDataRecord>();
      bool all = true;
      foreach (var q in want == "-" ? Array.Empty<string>() : want.Split(',', StringSplitOptions.RemoveEmptyEntries)) {
        Entity e = null;
        if (q[0] == '#') byHandle.TryGetValue(q[1..], out e);
        else if (int.TryParse(q, out int n) && n >= 0 && n < s.E.Count) made.TryGetValue(s.E[n], out e);
        if (e == null) { all = false; break; }
        own.Add(new ACadSharp.XData.ExtendedDataHandle(e.Handle));
      }
      if (!all) own.Clear();
      if (own.Count > 0) {
        own.Insert(0, new ACadSharp.XData.ExtendedDataString("AROUND"));
        if (w.S("ft") != "") own.Add(new ACadSharp.XData.ExtendedDataWorldCoordinate(P(T.Verts(w.S("ft"))[0])));
      }
      if (Islands(w.S("ov")) is { Length: > 0 } look) { own.Add(new ACadSharp.XData.ExtendedDataString("LOOK")); own.Add(new ACadSharp.XData.ExtendedDataString(look)); }
      if (h.ExtendedData.TryGet(Reader.App, out var had)) { had.Records.Clear(); had.Records.AddRange(own); }
      else if (own.Count > 0 || h.IsAssociative) h.ExtendedData.Add(Reader.App, new ACadSharp.XData.ExtendedData(own));
    }
  }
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
    if (r.I("tp", -1) is var tp && tp != Reader.Through(e)) e.Transparency = tp < 0 ? Transparency.ByLayer : new Transparency((short)tp);
  }

  Entity Make(Rec r, Entity old) {
    // Only the layer, colour or line type changed: the object itself stays.
    if (old != null) {
      var now = new Reader(doc).Record(old, r.Space);
      if (now != null) {
        var a = new Rec { Type = r.Type, F = new(r.F), Loops = r.Loops, Lines = r.Lines, Attribs = r.Attribs };
        foreach (var k in new[] { "la", "co", "tc", "lt", "ls", "lw", "tp" }) { a.F.Remove(k); if (now.F.TryGetValue(k, out var v)) a.F[k] = v; }
        if (now.Same(a)) { Props(old, r); return old; }
        old.GetType().GetProperty("Normal")?.SetValue(old, XYZ.AxisZ);
        if (old is LwPolyline or Polyline2D or Hatch) old.GetType().GetProperty("Elevation")?.SetValue(old, 0.0);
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
      // Where the first letter starts, for programs that do not work it out from the alignment.
      double w = t.Value.Length * t.Height * 0.8 * t.WidthFactor * h / 2, d = v == 0 ? t.Height : v == 1 ? t.Height / 2 : 0, c = Math.Cos(t.Rotation), q = Math.Sin(t.Rotation);
      t.InsertPoint = new XYZ(r.V[0][0] - w * c + d * q, r.V[0][1] - w * q - d * c, 0);
      if (r.S("bp") is { Length: > 0 } b) t.InsertPoint = P(T.Verts(b)[0]);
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
        // DWG keeps a curve either by its fit points or by its control points. The fit points alone would lose the smooth join of a closed one.
        if (r.S("ft") != "" && r.I("cl") == 0) p.FitPoints.AddRange(T.Verts(r.S("ft")).Select(P));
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
        var t = old as MText ?? new MText { LineSpacingStyle = LineSpacingStyleType.AtLeast };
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
        if (pages.TryGetValue(r.S("bl"), out var page)) return Page(r, old as PdfUnderlay, page);
        if (!doc.BlockRecords.TryGetValue(r.S("bl"), out var b)) return null;
        // A table of the file stays one when it is moved or turned; its cells are not touched.
        if (old is TableEntity table && table.Block == b && Math.Abs(table.XScale - r.N("sx", 1)) < 1e-9 && Math.Abs(table.YScale - r.N("sy", 1)) < 1e-9 && r.Loops.Count == 0) {
          double turn = r.N("ro") - table.Rotation, c = Math.Cos(turn), q = Math.Sin(turn);
          var d = table.HorizontalDirection;
          table.InsertPoint = P(v[0]);
          if (Math.Abs(turn) > 1e-12) { table.HorizontalDirection = new XYZ(d.X * c - d.Y * q, d.X * q + d.Y * c, 0); table.Rotation = r.N("ro"); }
          return table;
        }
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
        if (r.Loops.Count > 0) clips.Add((i, b, r));
        else if (Reader.Filter(i) != null) i.XDictionary.Remove("ACAD_FILTER");
        return i;
      }
      case "IMAGE": {
        string file = r.S("tx");
        var size = Pixels(file);
        var e = old as RasterImage;
        if (e == null || !Is(e.Definition?.FileName, file)) {
          var def = doc.ImageDefinitions?.FirstOrDefault(d => Is(d.FileName, file));
          if (def == null) {
            string n = Path.GetFileNameWithoutExtension(file.Replace('\\', '/')), name = n == "" ? "image" : n;
            for (int k = 1; doc.ImageDefinitions?.Any(d => Is(d.Name, name)) == true; ++k) name = n + k;
            def = new ImageDefinition(name) { FileName = file, Size = size, DefaultSize = new XY(1.0 / Math.Max(size.X, 1), 1.0 / Math.Max(size.X, 1)), IsLoaded = true };
          }
          e = new RasterImage(def) { Size = def.Size.X > 0 ? def.Size : size, Flags = ImageDisplayFlags.ShowImage | ImageDisplayFlags.ShowNotAlignedImage | ImageDisplayFlags.UseClippingBoundary, ShowImage = true };
        }
        double W = e.Size.X, H = e.Size.Y;
        e.InsertPoint = P(v[0]);
        e.UVector = new XYZ((v[1][0] - v[0][0]) / W, (v[1][1] - v[0][1]) / W, 0);
        e.VVector = new XYZ((v[2][0] - v[0][0]) / H, (v[2][1] - v[0][1]) / H, 0);
        e.ClippingState = r.Loops.Count > 0;
        e.ClipBoundaryVertices.Clear();
        if (r.Loops.Count > 0) { var q = T.Verts(r.Loops[0]); foreach (var k in q.Append(q[0])) e.ClipBoundaryVertices.Add(new XY(k[0] * W - 0.5, (1 - k[1]) * H - 0.5)); }
        else { e.ClipBoundaryVertices.Add(new XY(-0.5, -0.5)); e.ClipBoundaryVertices.Add(new XY(W - 0.5, H - 0.5)); }
        return e;
      }
      case "HATCH": return Hat(r, old as Hatch);
      case "DIMENSION": return Dim(r, old as Dimension);
      case "LEADER": {
        if (old is MultiLeader ml && r.S("dm") == "MULTILEADER" && Multi(ml, r)) return ml;
        if (old is Leader was && Reader.Note(was) is { } note) dropped.Add(note);
        var l = new Leader { Style = Ds(r.S("st", "Standard")), ArrowHeadEnabled = true, PathType = LeaderPathType.StraightLineSegments };
        l.Vertices.AddRange(v.Select(P));
        string text = r.S("rw", r.S("tx"));
        if (text != "") {
          var e = P(v[^1]);
          bool right = v.Length < 2 || v[^1][0] >= v[^2][0];
          double h = r.N("ht", 2.5);
          var m = new MText { LineSpacingStyle = LineSpacingStyleType.AtLeast, Value = text, InsertPoint = new XYZ(e.X + (right ? h / 2 : -h / 2), e.Y, 0), Height = h, AttachmentPoint = right ? AttachmentPointType.MiddleLeft : AttachmentPointType.MiddleRight, Style = Ds(r.S("st", "Standard")).Style ?? Ts("Standard") };
          Props(m, r);
          pending.Add(m);
          noted.Add((l, m));
          l.CreationType = LeaderCreationType.CreatedWithTextAnnotation;
          l.TextHeight = h;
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
        double tw = r.N("ro"), cx = v[1][0] - p.ViewTarget.X, cy = v[1][1] - p.ViewTarget.Y;
        p.TwistAngle = tw;
        p.ViewCenter = tw == 0 ? new XY(cx, cy) : new XY(cx * Math.Cos(tw) - cy * Math.Sin(tw), cx * Math.Sin(tw) + cy * Math.Cos(tw));
        p.Status = r.I("cl") != 0 ? p.Status | ViewportStatusFlags.ViewportZoomLocking : p.Status & ~ViewportStatusFlags.ViewportZoomLocking;
        Entity was = p.Boundary;
        var now = r.Loops.Count > 0 ? T.Verts(r.Loops[0]) : null;
        bool same = was != null && now != null && old != null && new Reader(doc).Record(p, "x") is { Loops.Count: > 0 } had && T.Alike(had.Loops[0], r.Loops[0], "v");
        if (was != null && !same) { dropped.Add(was); p.Boundary = null; p.Status &= ~ViewportStatusFlags.NonRectangularClipping; }
        if (now != null && now.Length > 2 && !same) {
          var line = new LwPolyline { IsClosed = true };
          foreach (var q in now) line.Vertices.Add(new LwPolyline.Vertex(new XY(v[0][0] + q[0] * p.Width, v[0][1] + q[1] * p.Height)));
          p.Boundary = line;
          p.Status |= ViewportStatusFlags.NonRectangularClipping;
          pending.Add(line);
        }
        var off = r.S("tx") == "" ? Array.Empty<string>() : r.S("tx").Split('\n');
        var has = p.FrozenLayers.Where(l => l != null).Select(l => l.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        if (!has.SetEquals(off)) { p.FrozenLayers.Clear(); foreach (var n in off) if (doc.Layers.TryGetValue(n, out var l)) p.FrozenLayers.Add(l); }
        return p;
      }
    }
    return null;
  }
  // A multileader of the file follows its new places, and keeps all else it has: its style, frame, arrows and landing.
  static bool Multi(MultiLeader m, Rec r) {
    var paths = Reader.Paths(m);
    var want = new List<double[][]> { r.V };
    want.AddRange(r.Loops.Select(T.Verts));
    if (paths.Count == 0 || paths.Count != want.Count || want.Any(q => q.Length < 2)) return false;
    var c = m.ContextData;
    double[] a = paths[0].v[^1], b = want[0][^1];
    var by = new XYZ(b[0] - a[0], b[1] - a[1], 0);
    foreach (var ((root, line, was), now) in paths.Zip(want)) {
      int tail = root.LandingDistance > 0 && now.Length > 2 ? 2 : 1;
      line.Points.Clear();
      foreach (var q in now.Take(now.Length - tail)) line.Points.Add(P(q));
      root.ConnectionPoint = P(now[^tail]);
      if (tail == 2) {
        double x = now[^1][0] - now[^2][0], y = now[^1][1] - now[^2][1], l = Math.Sqrt(x * x + y * y);
        if (l > 1e-12) { root.LandingDistance = l; root.Direction = new XYZ(x / l, y / l, 0); }
      }
    }
    c.ContentBasePoint += by;
    c.TextLocation += by;
    c.BlockContentLocation += by;
    c.BasePoint += by;
    if (c.HasTextContents && r.S("rw", r.S("tx")) is { Length: > 0 } text) c.TextLabel = text;
    double h = r.N("ht", 2.5);
    if (c.HasTextContents && h > 0 && Math.Abs(h - c.TextHeight) > 1e-9 * h) c.TextHeight = h;
    return true;
  }

  // The library doesn't write which text belongs to a leader, so a mark of our own says it: known once both have their number.
  readonly List<(Leader l, MText m)> noted = new();
  void Notes() {
    foreach (var (l, m) in noted) l.ExtendedData.Add(Reader.App, new ACadSharp.XData.ExtendedData(new ACadSharp.XData.ExtendedDataRecord[] { new ACadSharp.XData.ExtendedDataString("note"), new ACadSharp.XData.ExtendedDataHandle(m.Handle) }));
  }

  // Lines and texts that TABLE drew, as a table object with its picture. Only on the drawing's setting TABLEOBJECTS:
  // the library's issue 1321 says that AutoCAD 2020 refused a file with a table that it wrote.
  TableEntity Table(List<Rec> parts) {
    var x = new List<double>(); var y = new List<double>();
    double size = parts.Max(r => r.V.Max(q => Math.Abs(q[0]) + Math.Abs(q[1]))) * 1e-9 + 1e-9;
    void mark(List<double> l, double v) { if (!l.Any(q => Math.Abs(q - v) <= size)) l.Add(v); }
    var texts = new List<Rec>();
    foreach (var r in parts) {
      var v = r.V;
      if (r.Type is "TEXT" or "MTEXT" && r.N("ro") == 0) { texts.Add(r); continue; }
      if (r.Type != "LINE") return null;
      if (Math.Abs(v[0][0] - v[1][0]) <= size) mark(x, v[0][0]); else if (Math.Abs(v[0][1] - v[1][1]) <= size) mark(y, v[0][1]); else return null;
    }
    x.Sort(); y.Sort(); y.Reverse();
    if (x.Count < 2 || y.Count < 2 || parts.Count - texts.Count != x.Count + y.Count) return null;       // every line runs right through
    string n;
    do n = "*T" + ++picture; while (doc.BlockRecords.Contains(n));
    var pic = new BlockRecord(n) { Flags = ACadSharp.Blocks.BlockTypeFlags.Anonymous };
    var style = doc.TableStyles?.FirstOrDefault(q => Is(q.Name, "Design Studio") || Is(q.Name, "Shilpi"));
    if (style == null && doc.TableStyles != null) doc.TableStyles.Add(style = new TableStyle("Design Studio") { SuppressTitle = true, SuppressHeaderRow = true });
    var t = new TableEntity(pic) { InsertPoint = new XYZ(x[0], y[0], 0), HorizontalDirection = XYZ.AxisX };
    if (style != null) t.Style = style;
    var cells = new Rec[y.Count - 1, x.Count - 1];
    foreach (var r in texts) {
      var at = r.V[0];
      int c = x.FindLastIndex(q => q <= at[0]), w = y.FindLastIndex(q => q >= at[1]);
      if (c < 0 || w < 0 || c >= x.Count - 1 || w >= y.Count - 1 || cells[w, c] != null) return null;
      cells[w, c] = r;
    }
    doc.BlockRecords.Add(pic);
    foreach (var r in parts) {
      var q = new Rec { Type = r.Type, F = new(r.F) };
      double[] off(double[] p) => new[] { p[0] - x[0], p[1] - y[0] };
      q.Pts(r.V.Select(off));
      if (r.S("bp") is { Length: > 0 } bp) q.F["bp"] = T.Join(new[] { off(T.Verts(bp)[0]) });
      if (Make(q, null) is { } e) pic.Entities.Add(e);
    }
    for (int c = 0; c + 1 < x.Count; ++c) t.Columns.Add(new TableEntity.Column { Width = x[c + 1] - x[c] });
    for (int w = 0; w + 1 < y.Count; ++w) {
      var row = new TableEntity.Row { Height = y[w] - y[w + 1] };
      for (int c = 0; c + 1 < x.Count; ++c) {
        var cell = new TableEntity.Cell { Type = TableEntity.CellType.Text };
        var k = new TableEntity.CellContent { ContentType = TableEntity.TableCellContentType.Value };
        var r = cells[w, c];
        k.CadValue.SetValue(r == null ? "" : r.S("rw", r.S("tx")), CadValueType.String);
        if (r != null) { k.Format.HasData = true; k.Format.TextHeight = r.N("ht", 2.5); k.Format.TextStyle = Ts(r.S("st", "Standard")); k.Format.Alignment = r.I("at", 4) is > 0 and var a ? a : 7; }
        if (r != null) cell.Contents.Add(k);
        row.Cells.Add(cell);
      }
      t.Rows.Add(row);
    }
    Props(t, parts[0]);
    t.ExtendedData.Add(Reader.App, new ACadSharp.XData.ExtendedData(new ACadSharp.XData.ExtendedDataRecord[] { new ACadSharp.XData.ExtendedDataString("table") }));
    return t;
  }

  // Clips need the insert to be in the drawing already.
  readonly List<(Insert i, BlockRecord b, Rec r)> clips = new();
  void Clips() {
    foreach (var (i, b, r) in clips) try {
      i.XDictionary?.Remove("ACAD_FILTER");
      var root = i.XDictionary ?? i.CreateExtendedDictionary();
      var d = new CadDictionary("ACAD_FILTER");
      root.Add("ACAD_FILTER", d);
      double c = Math.Cos(i.Rotation), q = Math.Sin(i.Rotation), sx = i.XScale, sy = i.YScale, bx = b.BlockEntity.BasePoint.X, by = b.BlockEntity.BasePoint.Y;
      // World points of the boundary, and the way back from there into the block.
      double x0 = i.InsertPoint.X - (c * sx * bx - q * sy * by), y0 = i.InsertPoint.Y - (q * sx * bx + c * sy * by);
      var f = new SpatialFilter("SPATIAL") { Normal = XYZ.AxisZ, Origin = XYZ.Zero, DisplayBoundary = true,
        InsertTransform = Mat(1, 0, 0, 1, 0, 0), InverseInsertTransform = Mat(c / sx, q / sx, -q / sy, c / sy, -(c * x0 + q * y0) / sx, -(-q * x0 + c * y0) / sy) };
      f.BoundaryPoints.Clear();
      foreach (var p in T.Verts(r.Loops[0])) f.BoundaryPoints.Add(new XY(c * sx * p[0] - q * sy * p[1] + x0, q * sx * p[0] + c * sy * p[1] + y0));
      d.Add("SPATIAL", f);
    } catch (Exception x) { if (Environment.GetEnvironmentVariable("AKRITI_DWG_TRACE") != null) Console.Error.WriteLine(x); ++failed; }
  }
  // How many pixels a picture has, from its first bytes; 1000 by 1000 when it cannot be read.
  readonly Dictionary<string, XY> pixels = new();
  XY Pixels(string file) {
    if (pixels.TryGetValue(file, out var had)) return had;
    var got = s.I.FirstOrDefault(i => i[0] == file);
    return pixels[file] = got != null ? new XY(Math.Max(1, T.Num(got[1])), Math.Max(1, T.Num(got[2]))) : new XY(1000, 1000);
  }
  static XYZ Unit(double[] a, double[] b) { double x = b[0] - a[0], y = b[1] - a[1], l = Math.Sqrt(x * x + y * y); return l > 0 ? new XYZ(x / l, y / l, 0) : new XYZ(1, 0, 0); }

  // "Background=1,2,3;Islands=Nested"
  static Dictionary<string, string> Look(string s) {
    var o = new Dictionary<string, string>();
    foreach (var q in s.Split(';', StringSplitOptions.RemoveEmptyEntries)) if (q.IndexOf('=') is var i and > 0) o[q[..i]] = q[(i + 1)..];
    return o;
  }
  static string Islands(string s) => Look(s).TryGetValue("Islands", out var v) ? "Islands=" + v : "";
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
    if (r.S("bl") is var gr && gr != "") {
      var f = gr.Split('|');
      if (f.Length > 3) {
        static Color tc(string q) { int v = (int)T.Num(q); return new Color((byte)(v >> 16), (byte)(v >> 8), (byte)v); }
        h.GradientColor = new HatchGradientPattern(f[0]) { Enabled = true, Angle = r.N("pa"), Shift = T.Num(f[3]), IsSingleColorGradient = false, ColorTint = 0 };
        h.GradientColor.Colors.Clear();
        h.GradientColor.Colors.Add(new GradientColor { Value = 0, Color = tc(f[1]) });
        h.GradientColor.Colors.Add(new GradientColor { Value = 1, Color = tc(f[2]) });
        h.PatternAngle = 0;
        if (old != null) old.GradientColor = h.GradientColor;
      }
    }
    if (old != null) {                                    // keeps its gradient and colours
      old.IsSolid = solid;
      old.PatternScale = h.PatternScale;
      old.PatternAngle = h.PatternAngle;
      if (!(solid && Is(old.Pattern?.Name, "SOLID"))) old.Pattern = p;
      old.IsAssociative = false;
      old.Paths.Clear();
      h = old;
    }
    int? under = Look(r.S("ov")).TryGetValue("Background", out var bg) && bg.Split(',') is { Length: 3 } c3 ? (int)T.Num(c3[0]) << 16 | (int)T.Num(c3[1]) << 8 | (int)T.Num(c3[2]) : null;
    int code = unchecked((int)(under is { } u ? 0xC2000000u | (uint)u : 0xC8000000u));
    if (h.ExtendedData.TryGet(Reader.Under, out var xd)) { xd.Records.Clear(); xd.Records.Add(new ACadSharp.XData.ExtendedDataInteger32(code)); }
    else if (under != null) h.ExtendedData.Add(Reader.Under, new ACadSharp.XData.ExtendedData(new ACadSharp.XData.ExtendedDataRecord[] { new ACadSharp.XData.ExtendedDataInteger32(code) }));
    foreach (var l in r.Loops) {
      var path = new Hatch.BoundaryPath();
      var v = T.Verts(l);
      path.Edges.Add(new Hatch.BoundaryPath.Polyline(v.Select(q => new XYZ(q[0], q[1], q.Length > 2 ? q[2] : 0)), true));
      path.Flags = BoundaryPathFlags.Polyline | (h.Paths.Count == 0 ? BoundaryPathFlags.External : BoundaryPathFlags.Default);
      h.Paths.Add(path);
    }
    return h.Paths.Count > 0 ? h : null;
  }

  readonly HashSet<string> replaced = new(StringComparer.OrdinalIgnoreCase);           // pictures of dimensions that got a new one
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
      case "Jogged":                                         // a radius to other programs, with its kink in the picture
      case "Radius": { var k = old as DimensionRadius ?? new DimensionRadius(); k.DefinitionPoint = P(v[0]); k.AngleVertex = P(v[1]); d = k; } text = P(v[2]); break;
      case "Diameter": { var k = old as DimensionDiameter ?? new DimensionDiameter(); k.DefinitionPoint = new XYZ(2 * v[0][0] - v[1][0], 2 * v[0][1] - v[1][1], 0); k.AngleVertex = P(v[1]); d = k; } text = P(v[2]); break;
      case "Angular": { var k = old as DimensionAngular3Pt ?? new DimensionAngular3Pt(); k.AngleVertex = P(v[0]); k.FirstPoint = P(v[1]); k.SecondPoint = P(v[2]); k.DefinitionPoint = P(v[3]); d = k; } break;
      case "Ordinate": { var k = old as DimensionOrdinate ?? new DimensionOrdinate(); k.FeatureLocation = P(v[0]); k.LeaderEndpoint = P(v[1]); k.DefinitionPoint = P(v[2]); double o = r.N("ro"), ex = v[1][0] - v[0][0], ey = v[1][1] - v[0][1];
        k.IsOrdinateTypeX = Math.Abs(ex * Math.Cos(o) + ey * Math.Sin(o)) < Math.Abs(ey * Math.Cos(o) - ex * Math.Sin(o));
        k.HorizontalDirection = -o;
        d = k; } break;
      default: {
        // Arc length: kept as its picture, since the library cannot write that kind.
        var pic = Picture(r.S("bl"), 'U');
        return pic == null ? null : new Insert(pic);
      }
    }
    if (d != old || !r.S("st").Contains(Reader.Own)) d.Style = Ds(r.S("st", "Standard"));
    if (Picture(r.S("bl"), 'D') is { } b) { if (d.Block != null && d.Block != b) replaced.Add(d.Block.Name); d.Block = b; }
    d.Text = r.S("rw", r.S("tx"));
    var own = new List<ACadSharp.XData.ExtendedDataRecord>();
    if (r.S("ft") != "") { own.Add(new ACadSharp.XData.ExtendedDataString("BREAKS")); foreach (var q in T.Verts(r.S("ft")).Take(200)) own.Add(new ACadSharp.XData.ExtendedDataWorldCoordinate(P(q))); }
    if (r.S("dm") == "Jogged" && v.Length > 4) { own.Add(new ACadSharp.XData.ExtendedDataString("JOG")); own.Add(new ACadSharp.XData.ExtendedDataWorldCoordinate(P(v[3]))); own.Add(new ACadSharp.XData.ExtendedDataWorldCoordinate(P(v[4]))); }
    if (r.S("ov") is var words && words != "") { own.Add(new ACadSharp.XData.ExtendedDataString("LOOK")); for (int i = 0; i < words.Length; i += 200) own.Add(new ACadSharp.XData.ExtendedDataString(words.Substring(i, Math.Min(200, words.Length - i)))); }
    Codes.SetOwn(doc, d, Codes.Read(r.S("oc")));
    if (d.ExtendedData.TryGet(Reader.App, out var had)) { had.Records.Clear(); had.Records.AddRange(own); }
    else if (own.Count > 0) d.ExtendedData.Add(Reader.App, new ACadSharp.XData.ExtendedData(own));
    if (text is { } m) { d.TextMiddlePoint = m; d.IsTextUserDefinedLocation = true; }
    else {
      d.IsTextUserDefinedLocation = false;
      if (r.S("bl") is var q && pictures.TryGetValue(q, out var es) && es.FirstOrDefault(x => x.Type == "MTEXT") is { } t) d.TextMiddlePoint = P(t.V[0]);
    }
    d.AttachmentPoint = AttachmentPointType.MiddleCenter;
    if (d.LineSpacingFactor <= 0) { d.LineSpacingStyle = LineSpacingStyleType.AtLeast; d.LineSpacingFactor = 1; }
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
      if (l == null || fresh) {
        if (l == null) try {
          // Other programs expect the sheet's objects in a block of this kind of name.
          int n = 0;
          while (doc.BlockRecords.Contains("*Paper_Space" + n)) ++n;
          l = new Layout(p[0], doc.BlockRecords.Contains("*Paper_Space") ? "*Paper_Space" + n : "*Paper_Space");
          doc.Layouts.Add(l);
        } catch (Exception) { ++failed; continue; }
        l.PlotType = PlotType.LayoutInformation;
        l.UnprintableMargin = new PaperMargin(0, 0, 0, 0);
        l.PlotOriginX = l.PlotOriginY = 0;
        l.NumeratorScale = l.DenominatorScale = 1;
        l.PaperRotation = PlotRotation.NoRotation;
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
      if (!blocks.Contains(b.Name) && replaced.Contains(b.Name)) try { doc.BlockRecords.Remove(b.Name); } catch (Exception) { }
      else if (!names.Contains(b.Name) && !blocks.Contains(b.Name) && b.Layout == null && !b.Name.StartsWith('*') && !b.Name.StartsWith('_')) try { doc.BlockRecords.Remove(b.Name); } catch (Exception) { }
  }
}

static class Ext {
  public static void StatusFlags(this Viewport v, bool on) { if (on) v.Status |= ViewportStatusFlags.CurrentlyAlwaysEnabled; }
}

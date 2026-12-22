// A PDF page as a drawing: lines, arcs, fills, texts and pictures, in inches, the page's lower left corner at 0,0.
// PdfPig (Apache-2.0) takes the page apart; this puts the pieces down in the order the page paints them.
using System.IO.Compression;
using System.Text;
using UglyToad.PdfPig;
using UglyToad.PdfPig.Content;
using UglyToad.PdfPig.Core;
using UglyToad.PdfPig.Filters;
using UglyToad.PdfPig.Geometry;
using UglyToad.PdfPig.Graphics;
using UglyToad.PdfPig.Graphics.Colors;
using UglyToad.PdfPig.Graphics.Operations;
using UglyToad.PdfPig.Outline.Destinations;
using UglyToad.PdfPig.Parser;
using UglyToad.PdfPig.PdfFonts;
using UglyToad.PdfPig.Tokenization.Scanner;
using UglyToad.PdfPig.Tokens;
using UglyToad.PdfPig.XObjects;

namespace AkritiDwg;

sealed class PdfSheet { public double W, H; public List<Rec> E = new(); public Dictionary<string, string> Lines = new(); public SortedDictionary<string, int> Left = new(); }

static class Pdf {
  // How the page is wanted: as something to trace over, with letters as shapes, or as objects to work on, with letters as texts.
  public static bool Objects;
  public static string Pictures = "";                      // the folder that gets the page's pictures
  public static string Tag = "pdf";
  public static HashSet<string> Hidden = new();            // layers that are off

  static PdfDocument Load(string path) => PdfDocument.Open(path, new ParsingOptions { UseLenientParsing = true, SkipMissingFonts = true });

  public static void Info(string path, string to) {
    using var d = Load(path);
    var o = new StringBuilder();
    for (int i = 1; i <= d.NumberOfPages; ++i) { var p = d.GetPage(i); o.Append(T.Str(p.Width / 72)).Append('\t').Append(T.Str(p.Height / 72)).Append('\n'); }
    File.WriteAllText(to, o.ToString(), new UTF8Encoding(false));
  }

  public static void Read(string path, string to, int page, StringBuilder remarks) {
    using var d = Load(path);
    if (page < 1 || page > d.NumberOfPages) throw new InvalidDataException("there is no page " + page);
    try {
      if (d.Structure.Catalog.CatalogDictionary.TryGet(NameToken.Create("OCProperties"), out var oc) && Solid(d, oc) is DictionaryToken op && op.TryGet(NameToken.Create("D"), out var dd) && Solid(d, dd) is DictionaryToken def && def.TryGet(NameToken.Create("OFF"), out var off) && Solid(d, off) is ArrayToken list)
        foreach (var x in list.Data) if (Solid(d, x) is DictionaryToken g && Name(g) is string n) Hidden.Add(n);
    } catch (Exception) { }
    d.AddPageFactory<PdfSheet, SheetFactory>();
    var s = d.GetPage<PdfSheet>(page);
    var o = new StringBuilder("AKRITI-DRAWING\t1\n");
    o.Append("U\t2\t4\t0\t0\tInches\t1\t0.1\t0\t0\t0\tStandard\tStandard\t256\t-\tByLayer\t-1\t1\t0\n");
    foreach (var (p, n) in s.Lines) o.Append("T\t").Append(n).Append('\t').Append(p).Append("\tDashes from a PDF\n");
    foreach (var n in s.E.Select(e => e.S("la", "0")).Distinct()) if (n != "0") o.Append("L\t").Append(T.Esc(n)).Append("\t7\t-\tContinuous\t-3\t1\t0\t0\t1\t").Append(n.EndsWith('%') ? n[(n.LastIndexOf(' ') + 1)..^1] : "0").Append("\t\n");
    foreach (var n in s.E.Select(e => e.S("st")).Distinct()) if (n != "") o.Append("S\t").Append(T.Esc(n)).Append('\t').Append(T.Esc(n[4..] + ".ttf")).Append("\t0\t1\t0\n");
    o.Append("G\t0\t0\t").Append(T.Str(s.W)).Append('\t').Append(T.Str(s.H)).Append("\tSTANDARD\t\n");
    foreach (var e in s.E) e.Write(o);
    File.WriteAllText(to, o.ToString(), new UTF8Encoding(false));
    if (s.Left.Count > 0) remarks.AppendLine("Left out: " + string.Join(", ", s.Left.Select(x => $"{x.Value} {x.Key}")) + ".");
  }
  static IToken Solid(PdfDocument d, IToken t) { for (int i = 0; t is IndirectReferenceToken r && i < 9; ++i) t = d.Structure.GetObject(r.Data)?.Data; return t; }
  public static string Name(DictionaryToken g) => !g.TryGet(NameToken.Name, out var n) ? null : n is StringToken s ? s.Data : n is HexToken h ? h.Data : null;
}

sealed class SheetFactory : BasePageFactory<PdfSheet> {
  public SheetFactory(IPdfTokenScanner s, IResourceStore r, ILookupFilterProvider f, IPageContentParser p, ParsingOptions o) : base(s, r, f, p, o) { }
  protected override PdfSheet ProcessPage(int number, DictionaryToken dict, NamedDestinations dest, MediaBox media, CropBox crop, UserSpaceUnit unit, PageRotationDegrees turn, TransformationMatrix start, IReadOnlyList<IGraphicsStateOperation> ops) =>
    new Painter(number, ResourceStore, PdfScanner, PageContentParser, FilterProvider, crop, unit, turn, start, ParsingOptions).Process(number, ops);
}

sealed class Painter : BaseStreamProcessor<PdfSheet> {
  const double In = 1 / 72.0;
  readonly PdfSheet sheet = new();
  readonly List<List<Seg>> path = new();                   // in inches on the page
  readonly Stack<List<double[]>> clips = new();            // what may show: always bulging outwards, so cutting is simple
  readonly Stack<string> layers = new();
  List<double[]> clip;
  FillingRule? cutting;
  P at, from;
  int pictures;

  record struct P(double X, double Y) {
    public static P operator +(P a, P b) => new(a.X + b.X, a.Y + b.Y);
    public static P operator -(P a, P b) => new(a.X - b.X, a.Y - b.Y);
    public static P operator *(P a, double k) => new(a.X * k, a.Y * k);
    public double Dot(P b) => X * b.X + Y * b.Y;
    public double Cross(P b) => X * b.Y - Y * b.X;
    public double Length => Math.Sqrt(X * X + Y * Y);
  }
  // A straight piece, or an arc when Bulge is not 0.
  record struct Seg(P A, P B, double Bulge);

  public Painter(int number, IResourceStore r, IPdfTokenScanner s, IPageContentParser p, ILookupFilterProvider f, CropBox crop, UserSpaceUnit unit, PageRotationDegrees turn, TransformationMatrix start, ParsingOptions o) : base(number, r, s, p, f, crop, unit, turn, start, o) {
    var b = crop.GetVisibleBounds(turn);
    sheet.W = b.Width * In;
    sheet.H = b.Height * In;
    clip = new() { new[] { 0.0, 0 }, new[] { sheet.W, 0 }, new[] { sheet.W, sheet.H }, new[] { 0, sheet.H } };
  }
  public override PdfSheet Process(int number, IReadOnlyList<IGraphicsStateOperation> ops) {
    ProcessOperations(ops);
    if (Pdf.Objects) JoinTexts();
    return sheet;
  }
  protected override void ProcessOperations(IReadOnlyList<IGraphicsStateOperation> ops) {
    // One thing that can't be read doesn't stop the rest.
    foreach (var op in ops) try { op.Run(this); } catch (Exception e) when (e is not OutOfMemoryException) { Lost("thing that could not be read"); }
  }
  void Lost(string what) => sheet.Left[what] = sheet.Left.GetValueOrDefault(what) + 1;

  P To(double x, double y) { var (a, b) = CurrentTransformationMatrix.Transform(x, y); return new(a * In, b * In); }

  // ---- state ----
  public override void PushState() { base.PushState(); clips.Push(clip); }
  public override void PopState() { base.PopState(); if (clips.Count > 0) clip = clips.Pop(); }
  public override void BeginMarkedContent(NameToken name, NameToken id, DictionaryToken set) {
    string n = null;
    try { if (name.Data == "OC") { var q = set ?? (id != null ? ResourceStore.GetMarkedContentPropertiesDictionary(id) : null); if (q != null) n = Pdf.Name(q); } } catch (Exception) { }
    layers.Push(n ?? (layers.Count > 0 ? layers.Peek() : null));
  }
  public override void EndMarkedContent() { if (layers.Count > 0) layers.Pop(); }
  string Layer => layers.Count > 0 ? layers.Peek() : null;
  bool Off => Layer is string n && Pdf.Hidden.Contains(n);

  // ---- paths ----
  public override void BeginSubpath() { }
  public override PdfPoint? CloseSubpath() { Shut(); return null; }
  void Shut() { if (path.Count > 0 && path[^1].Count > 0 && (at - from).Length > 1e-9) { path[^1].Add(new(at, from, 0)); at = from; } }
  public override void MoveTo(double x, double y) { from = at = To(x, y); path.Add(new()); }
  public override void LineTo(double x, double y) { if (path.Count == 0) { MoveTo(x, y); return; } var b = To(x, y); path[^1].Add(new(at, b, 0)); at = b; }
  public override void BezierCurveTo(double x2, double y2, double x3, double y3) { if (path.Count > 0) Curve(path[^1], at, at, To(x2, y2), at = To(x3, y3)); }
  public override void BezierCurveTo(double x1, double y1, double x2, double y2, double x3, double y3) { if (path.Count > 0) { var a = at; Curve(path[^1], a, To(x1, y1), To(x2, y2), at = To(x3, y3)); } }
  public override void Rectangle(double x, double y, double w, double h) { MoveTo(x, y); LineTo(x + w, y); LineTo(x + w, y + h); LineTo(x, y + h); Shut(); }
  public override void ClosePath() => Shut();
  public override void EndPath() { if (cutting != null) Cut(); path.Clear(); cutting = null; }
  public override void StrokePath(bool close) { if (close) Shut(); Stroke(); EndPath(); }
  public override void FillPath(FillingRule rule, bool close) { if (close) Shut(); Fill(); EndPath(); }
  public override void FillStrokePath(FillingRule rule, bool close) { if (close) Shut(); Fill(); Stroke(); EndPath(); }
  public override void ModifyClippingIntersect(FillingRule rule) => cutting = rule;
  protected override void ClipToRectangle(PdfRectangle r, FillingRule rule) {
    P p(PdfPoint q) => new(q.X * In, q.Y * In);
    clip = Inside(new() { p(r.BottomLeft), p(r.BottomRight), p(r.TopRight), p(r.TopLeft) }, clip).Select(q => new[] { q.X, q.Y }).ToList();
  }

  // A curve as arcs that stay within a hair of it.
  static void Curve(List<Seg> to, P a, P b, P c, P d, int depth = 0) {
    P On(double t) { double s = 1 - t; return a * (s * s * s) + b * (3 * s * s * t) + c * (3 * s * t * t) + d * (t * t * t); }
    var m = On(0.5);
    double chord = (d - a).Length, size = Math.Max(chord, Math.Max((b - a).Length, (c - a).Length));
    if (size < 1e-9) return;
    double tol = Math.Min(2e-3, size * 2e-3);
    double sag = chord < 1e-12 ? 0 : (d - a).Cross(m - a) / chord;
    double lift = (m - (a + d) * 0.5).Length;
    // The middle must lie across the middle of the chord, and the quarters on the same arc.
    double bulge = chord < 1e-12 ? 0 : -2 * sag / chord;
    bool good = chord > 1e-12 && Math.Abs(lift - Math.Abs(sag)) < tol && Math.Abs(bulge) <= 1.01;
    if (good) {
      var q1 = On(0.25); var q3 = On(0.75);
      if (Math.Abs(bulge) < 1e-4) good = Math.Abs((d - a).Cross(q1 - a)) / chord < tol && Math.Abs((d - a).Cross(q3 - a)) / chord < tol && (d - a).Dot(q1 - a) > 0 && (d - a).Dot(q3 - d) < 0;
      else { var (o, r) = Centre(a, d, bulge); good = Math.Abs((q1 - o).Length - r) < tol && Math.Abs((q3 - o).Length - r) < tol; }
    }
    if (good || depth > 6) { to.Add(new(a, d, Math.Abs(bulge) < 1e-4 ? 0 : bulge)); return; }
    P ab = (a + b) * 0.5, bc = (b + c) * 0.5, cd = (c + d) * 0.5, l = (ab + bc) * 0.5, r2 = (bc + cd) * 0.5;
    Curve(to, a, ab, l, m, depth + 1);
    Curve(to, m, r2, cd, d, depth + 1);
  }
  static (P, double) Centre(P a, P b, double bulge) {
    var c = b - a;
    double n = c.Length, r = n * (1 + bulge * bulge) / (4 * Math.Abs(bulge)), h = n * (1 - bulge * bulge) / (4 * bulge);
    return ((a + b) * 0.5 + new P(-c.Y / n, c.X / n) * h, r);
  }
  static List<P> Flat(List<Seg> s, bool closed) {
    var o = new List<P>();
    foreach (var g in s) {
      if (o.Count == 0) o.Add(g.A);
      if (g.Bulge != 0) {
        var (c, r) = Centre(g.A, g.B, g.Bulge);
        double turn = 4 * Math.Atan(g.Bulge), a0 = Math.Atan2(g.A.Y - c.Y, g.A.X - c.X);
        int n = Math.Max(2, (int)Math.Ceiling(Math.Abs(turn) / (Math.PI / 12)));
        for (int i = 1; i < n; ++i) o.Add(new(c.X + r * Math.Cos(a0 + turn * i / n), c.Y + r * Math.Sin(a0 + turn * i / n)));
      }
      o.Add(g.B);
    }
    if (closed && o.Count > 1 && (o[0] - o[^1]).Length < 1e-9) o.RemoveAt(o.Count - 1);
    return o;
  }

  // ---- what may show ----
  static double Area(List<P> p) { double a = 0; for (int i = 0; i < p.Count; ++i) a += p[i].Cross(p[(i + 1) % p.Count]); return a / 2; }
  // The part of an outline inside a convex one.
  static List<P> Inside(List<P> p, List<double[]> c) {
    for (int i = 0; i < c.Count && p.Count > 0; ++i) {
      P a = new(c[i][0], c[i][1]), b = new(c[(i + 1) % c.Count][0], c[(i + 1) % c.Count][1]), d = b - a;
      var o = new List<P>();
      for (int j = 0; j < p.Count; ++j) {
        P u = p[j], v = p[(j + 1) % p.Count];
        double s = d.Cross(u - a), t = d.Cross(v - a);
        if (s >= 0) o.Add(u);
        if (s > 0 && t < 0 || s < 0 && t > 0) o.Add(u + (v - u) * (s / (s - t)));
      }
      p = o;
    }
    return p;
  }
  void Cut() {
    var all = path.Where(s => s.Count > 0).Select(s => Flat(s, true)).Where(p => p.Count > 2 && Math.Abs(Area(p)) > 1e-12).ToList();
    if (all.Count == 0) { if (path.Count > 0) clip = new(); return; }
    List<P> to = all[0];
    bool bulges = all.Count == 1;
    if (bulges) {
      if (Area(to) < 0) to.Reverse();
      for (int i = 0; i < to.Count && bulges; ++i) bulges = (to[(i + 1) % to.Count] - to[i]).Cross(to[(i + 2) % to.Count] - to[(i + 1) % to.Count]) > -1e-9;
    }
    // Other shapes cut by the box around them.
    if (!bulges) { double x0 = all.Min(p => p.Min(q => q.X)), x1 = all.Max(p => p.Max(q => q.X)), y0 = all.Min(p => p.Min(q => q.Y)), y1 = all.Max(p => p.Max(q => q.Y)); to = new() { new(x0, y0), new(x1, y0), new(x1, y1), new(x0, y1) }; }
    clip = Inside(to, clip).Select(q => new[] { q.X, q.Y }).ToList();
  }
  // 1 all of it shows, -1 none, 0 some.
  int Shows(IEnumerable<P> p) {
    if (clip.Count < 3) return -1;
    bool all = true;
    for (int i = 0; i < clip.Count; ++i) {
      P a = new(clip[i][0], clip[i][1]), d = new P(clip[(i + 1) % clip.Count][0], clip[(i + 1) % clip.Count][1]) - a;
      double n = d.Length;
      if (n < 1e-12) continue;
      bool any = false;
      foreach (var q in p) { double s = d.Cross(q - a) / n; if (s > -1e-6) any = true; if (s < -1e-3) all = false; }
      if (!any) return -1;
    }
    return all ? 1 : 0;
  }

  // ---- putting objects down ----
  static (int r, int g, int b) Rgb(IColor c) {
    try { var (r, g, b) = c.ToRGBValues(); int f(double v) => Math.Clamp((int)Math.Round(v * 255), 0, 255); return (f(r), f(g), f(b)); } catch (Exception) { return (128, 128, 128); }
  }
  Rec New(string type, IColor c, double alpha, string kind) {
    var (r, g, b) = Rgb(c);
    var e = new Rec { Type = type };
    // Something half clear goes on a layer that is as clear.
    if (Pdf.Objects || Layer != null || alpha < 0.995) e.Set("la", "PDF_" + (Layer ?? kind) + (alpha < 0.995 ? " " + Math.Clamp((int)Math.Round(10 * (1 - alpha)) * 10, 10, 90) + "%" : ""), "0");
    if (r + g + b <= 36) e.Set("co", 7, 256); else { e.Set("co", 7, 256); e.Set("tc", ((r << 16) | (g << 8) | b).ToString()); }
    sheet.E.Add(e);
    return e;
  }
  static bool White(IColor c) { var (r, g, b) = Rgb(c); return r > 250 && g > 250 && b > 250; }
  bool Dark;                                               // the page has a dark ground, so white shows on it

  static readonly int[] weights = { 0, 5, 9, 13, 15, 18, 20, 25, 30, 35, 40, 50, 53, 60, 70, 80, 90, 100, 106, 120, 140, 158, 200, 211 };
  void Stroke() {
    if (Off) return;
    var st = GetCurrentState();
    if (White(st.CurrentStrokingColor) && !Dark) return;
    var m = CurrentTransformationMatrix;
    double k = Math.Sqrt(Math.Abs(m.A * m.D - m.B * m.C)), mm = st.LineWidth * k * In * 2540;
    int w = weights.MinBy(x => Math.Abs(x - mm));
    var dash = st.LineDashPattern.Array?.Select(x => x * k * In).ToArray() ?? Array.Empty<double>();
    if (dash.Length % 2 == 1) dash = dash.Concat(dash).ToArray();
    if (dash.Sum() < 1e-4) dash = Array.Empty<double>();
    foreach (var s in path) {
      if (s.Count == 0) continue;
      bool closed = s.Count > 1 && (s[^1].B - s[0].A).Length < 1e-7;
      var flat = Flat(s, false);
      int shows = Shows(flat);
      if (shows < 0) continue;
      // Dashes are real pieces on a page to trace over, as the size it gets there isn't known here.
      bool pieces = dash.Length > 0 && !Pdf.Objects && flat.Zip(flat.Skip(1), (a, b) => (b - a).Length).Sum() / dash.Sum() < 400;
      if (shows > 0 && !pieces) { Line(s, closed, st, w, dash); continue; }
      foreach (var run in pieces ? Dashes(flat, dash, st.LineDashPattern.Phase * k * In) : new[] { flat }) foreach (var q in Within(run)) Line(q.Zip(q.Skip(1), (a, b) => new Seg(a, b, 0)).ToList(), false, st, w, pieces ? Array.Empty<double>() : dash);
    }
  }
  static IEnumerable<List<P>> Dashes(List<P> p, double[] d, double phase) {
    int i = 0;
    double left = phase;
    while (left >= d[i]) { left -= d[i]; i = (i + 1) % d.Length; }
    left = d[i] - left;
    var run = new List<P> { p[0] };
    for (int j = 0; j + 1 < p.Count; ++j) {
      P a = p[j], b = p[j + 1];
      double n = (b - a).Length, t = 0;
      if (n < 1e-12) continue;
      while (n - t > left) {
        t += left;
        var c = a + (b - a) * (t / n);
        if (i % 2 == 0) { run.Add(c); yield return run; }
        run = new() { c };
        i = (i + 1) % d.Length;
        left = Math.Max(d[i], 1e-6);
      }
      left -= n - t;
      run.Add(b);
    }
    if (i % 2 == 0 && run.Count > 1) yield return run;
  }
  IEnumerable<List<P>> Within(List<P> p) {
    var run = new List<P>();
    for (int i = 0; i + 1 < p.Count; ++i) {
      P a = p[i], b = p[i + 1];
      double t0 = 0, t1 = 1;
      for (int j = 0; j < clip.Count && t0 < t1; ++j) {
        P u = new(clip[j][0], clip[j][1]), d = new P(clip[(j + 1) % clip.Count][0], clip[(j + 1) % clip.Count][1]) - u;
        double s = d.Cross(a - u), t = d.Cross(b - u);
        if (s < 0 && t < 0) t1 = -1; else if (s < 0) t0 = Math.Max(t0, s / (s - t)); else if (t < 0) t1 = Math.Min(t1, s / (s - t));
      }
      if (t1 <= t0) { if (run.Count > 1) yield return run; run = new(); continue; }
      if (t0 > 0 || run.Count == 0) { if (run.Count > 1) yield return run; run = new() { a + (b - a) * t0 }; }
      run.Add(a + (b - a) * t1);
      if (t1 < 1) { yield return run; run = new(); }
    }
    if (run.Count > 1) yield return run;
  }
  void Line(List<Seg> s, bool closed, CurrentGraphicsState st, int w, double[] dash) {
    s = s.Where(g => (g.B - g.A).Length > 1e-9).ToList();
    if (s.Count == 0) return;
    Rec e;
    double al = st.AlphaConstantStroking;
    if (s.Count == 1 && s[0].Bulge == 0) e = New("LINE", st.CurrentStrokingColor, al, "Geometry").Pts(new[] { new[] { R(s[0].A.X), R(s[0].A.Y) }, new[] { R(s[0].B.X), R(s[0].B.Y) } });
    else if (s.All(g => g.Bulge != 0) && Round(s) is (P c, double r)) {
      e = New(closed ? "CIRCLE" : "ARC", st.CurrentStrokingColor, al, "Geometry").Pts(new[] { new[] { c.X, c.Y } }).Set("r", r);
      if (!closed) {
        double ang(P p) => Math.Atan2(p.Y - c.Y, p.X - c.X);
        double a0 = ang(s[0].A), a1 = ang(s[^1].B);
        if (s[0].Bulge < 0) (a0, a1) = (a1, a0);
        if (a0 < 0) a0 += 2 * Math.PI;
        while (a1 <= a0) a1 += 2 * Math.PI;
        e.Set("a0", a0).Set("a1", a1, 2 * Math.PI);
      }
    } else {
      var v = s.Select(g => g.Bulge != 0 ? new[] { R(g.A.X), R(g.A.Y), R(g.Bulge) } : new[] { R(g.A.X), R(g.A.Y) }).ToList();
      if (!closed) v.Add(new[] { R(s[^1].B.X), R(s[^1].B.Y) });
      e = New("LWPOLYLINE", st.CurrentStrokingColor, al, "Geometry").Pts(v).Set("cl", closed ? 1 : 0);
    }
    e.Set("lw", w, -1);
    if (dash.Length > 0) {
      var pat = string.Join(",", dash.Select((x, i) => T.Str(Math.Round(i % 2 == 0 ? x : -x, 5))));
      if (!sheet.Lines.ContainsKey(pat)) sheet.Lines[pat] = "PDF_Dash" + (sheet.Lines.Count + 1);
      e.Set("lt", sheet.Lines[pat], "ByLayer");
    }
  }
  static (P, double)? Round(List<Seg> s) {
    var (c, r) = Centre(s[0].A, s[0].B, s[0].Bulge);
    double tol = Math.Max(1e-4, r * 3e-3), x = c.X, y = c.Y, z = r;
    foreach (var g in s.Skip(1)) { var (d, q) = Centre(g.A, g.B, g.Bulge); if ((d - c).Length > tol || Math.Abs(q - r) > tol || g.Bulge * s[0].Bulge < 0) return null; x += d.X; y += d.Y; z += q; }
    return (new P(x / s.Count, y / s.Count), z / s.Count);
  }
  static double R(double v) => Math.Round(v, 6);
  static string Points(IEnumerable<P> p) => T.Join(p.Select(q => new[] { R(q.X), R(q.Y) }));
  static string Loop(List<Seg> s) => T.Join(s.Select(g => g.Bulge != 0 ? new[] { R(g.A.X), R(g.A.Y), R(g.Bulge) } : new[] { R(g.A.X), R(g.A.Y) }));

  void Fill() {
    if (Off) return;
    var st = GetCurrentState();
    var loops = new List<string>();
    var outline = new List<List<P>>();
    foreach (var s0 in path) {
      var s = s0.Where(g => (g.B - g.A).Length > 1e-9).ToList();
      if (s.Count == 0) continue;
      if ((s[^1].B - s[0].A).Length > 1e-9) s.Add(new(s[^1].B, s[0].A, 0));
      var flat = Flat(s, true);
      int shows = Shows(flat);
      if (shows < 0 || flat.Count < 3 || Math.Abs(Area(flat)) < 1e-9) continue;
      if (shows == 0) { flat = Inside(flat, clip); if (flat.Count < 3) continue; loops.Add(Points(flat)); } else loops.Add(Loop(s));
      outline.Add(flat);
    }
    if (loops.Count == 0) return;
    double x0 = outline.Min(p => p.Min(q => q.X)), x1 = outline.Max(p => p.Max(q => q.X)), y0 = outline.Min(p => p.Min(q => q.Y)), y1 = outline.Max(p => p.Max(q => q.Y));
    bool white = White(st.CurrentNonStrokingColor), page = (x1 - x0) * (y1 - y0) > 0.5 * sheet.W * sheet.H && loops.Count == 1;
    if (page && !white) { var (r, g, b) = Rgb(st.CurrentNonStrokingColor); if (r + g + b < 240) Dark = true; }
    if (white && !Dark) {
      // White on paper hides what lies under it, and is nothing by itself.
      if (sheet.E.Count == 0 || Pdf.Objects || st.AlphaConstantNonStroking < 0.9) return;
      foreach (var p in outline) New("WIPEOUT", st.CurrentNonStrokingColor, 1, "Solid fills").Pts(p.Select(q => new[] { R(q.X), R(q.Y) })).Set("cl", 1);
      return;
    }
    // Many programs draw a line as a very thin filled strip.
    if (loops.Count == 1 && outline[0].Count == 4 && Strip(outline[0]) is (P a, P z, double w)) {
      New("LINE", st.CurrentNonStrokingColor, st.AlphaConstantNonStroking, "Geometry").Pts(new[] { new[] { a.X, a.Y }, new[] { z.X, z.Y } }).Set("lw", weights.MinBy(q => Math.Abs(q - w * 2540)), -1);
      return;
    }
    Solid(loops, st.CurrentNonStrokingColor, st.AlphaConstantNonStroking, "Solid fills");
  }
  static (P, P, double)? Strip(List<P> p) {
    double l0 = (p[1] - p[0]).Length, l1 = (p[2] - p[1]).Length, l2 = (p[3] - p[2]).Length, l3 = (p[0] - p[3]).Length;
    if (l0 > l1) return l1 < 0.03 && l3 < 0.03 && l0 > 12 * l1 ? ((p[0] + p[3]) * 0.5, (p[1] + p[2]) * 0.5, l1) : null;
    return l0 < 0.03 && l2 < 0.03 && l1 > 12 * l0 ? ((p[0] + p[1]) * 0.5, (p[2] + p[3]) * 0.5, l0) : null;
  }
  void Solid(List<string> loops, IColor c, double alpha, string kind) { var e = New("HATCH", c, alpha, kind); e.Set("pt", "SOLID", ""); e.Loops.AddRange(loops); }
  public override void PaintShading(NameToken name) => Lost("shaded area(s)");

  // ---- letters ----
  sealed class Word { public Rec E; public P At, End, Along; public double Size, Space; public string Font, Key; public StringBuilder Text = new(); }
  readonly List<Word> words = new();
  Rec letters;                                             // the shapes of the letters of one piece of text
  int run = -1;
  public override void BeginText() { base.BeginText(); letters = null; }
  public override void EndText() { base.EndText(); letters = null; }
  public override void RenderGlyph(IFont font, CurrentGraphicsState st, double size, double points, int code, string text, long offset, in TransformationMatrix render, in TransformationMatrix line, in TransformationMatrix page, CharacterBoundingBox box) {
    if (Off) return;
    var mode = st.FontState.TextRenderingMode;
    if (mode is TextRenderingMode.Neither or TextRenderingMode.NeitherClip) return;
    var color = mode is TextRenderingMode.Stroke or TextRenderingMode.StrokeClip ? st.CurrentStrokingColor : st.CurrentNonStrokingColor;
    if (White(color) && !Dark) return;
    var all = render.Multiply(line).Multiply(page);
    P put(double x, double y) { var (a, b) = all.Transform(x, y); return new(a * In, b * In); }
    P o = put(0, 0), end = put(box.Width, 0), up = put(0, 1) - o;
    if (Shows(new[] { o, end, o + up }) < 0) return;
    if (!Pdf.Objects && font.TryGetNormalisedPath(code, out var shape) && shape.Count > 0) {
      var loops = new List<string>();
      foreach (var sub in shape) {
        var s = new List<Seg>();
        P first = default, now = default;
        foreach (var c in sub.Commands) switch (c) {
          case PdfSubpath.Move m: first = now = put(m.Location.X, m.Location.Y); break;
          case PdfSubpath.Line l: { var b = put(l.To.X, l.To.Y); s.Add(new(now, b, 0)); now = b; break; }
          case PdfSubpath.CubicBezierCurve b: { var d = put(b.EndPoint.X, b.EndPoint.Y); Curve(s, now, put(b.FirstControlPoint.X, b.FirstControlPoint.Y), put(b.SecondControlPoint.X, b.SecondControlPoint.Y), d); now = d; break; }
          case PdfSubpath.QuadraticBezierCurve q: { var d = put(q.EndPoint.X, q.EndPoint.Y); var k = put(q.ControlPoint.X, q.ControlPoint.Y); Curve(s, now, now + (k - now) * (2 / 3.0), d + (k - d) * (2 / 3.0), d); now = d; break; }
        }
        if (s.Count > 1) loops.Add(Loop(s));
      }
      if (loops.Count == 0) return;
      if (letters == null || run != TextSequence || letters.Loops.Count > 400) { Solid(loops, color, st.AlphaConstantNonStroking, "Text"); letters = sheet.E[^1]; run = TextSequence; }
      else letters.Loops.AddRange(loops);
      return;
    }
    if (string.IsNullOrEmpty(text) || text.All(char.IsControl)) return;
    double height = Math.Abs(up.Length);
    if (height < 1e-6 || (end - o).Length < 1e-9 && !string.IsNullOrWhiteSpace(text)) return;
    var along = (end - o).Length > 1e-9 ? (end - o) * (1 / (end - o).Length) : new P(up.Y, -up.X) * (1 / height);
    string name = Face(font);
    var (r, g, bl) = Rgb(color);
    var key = $"{name}|{r},{g},{bl}|{Layer}";
    // Letters that follow each other on one line make one text.
    for (int i = words.Count - 1; i >= Math.Max(0, words.Count - 6); --i) {
      var w = words[i];
      if (w.Key != key || Math.Abs(w.Size - height) > 0.02 * height || w.Along.Dot(along) < 0.9998) continue;
      var d = o - w.End;
      double gap = d.Dot(w.Along), off = Math.Abs(w.Along.Cross(d));
      if (off > 0.08 * height || gap < -0.35 * height || gap > 0.9 * height) continue;
      if (gap > 0.17 * height && w.Text.Length > 0 && w.Text[^1] != ' ' && !text.StartsWith(' ')) w.Text.Append(' ');
      w.Text.Append(text);
      w.End = end;
      return;
    }
    if (string.IsNullOrWhiteSpace(text)) return;
    var e = New("TEXT", color, st.AlphaConstantNonStroking, "Text");
    words.Add(new() { E = e, At = o, End = end, Along = along, Size = height, Font = name, Key = key, Text = new(text) });
    if (!Pdf.Objects) { Finish(words[^1]); }
  }
  static string Face(IFont f) {
    string n = f.Details?.Name ?? f.Name?.Data ?? "Arial";
    int i = n.IndexOf('+');
    if (i == 6) n = n[7..];
    i = n.IndexOfAny(new[] { ',', '-' });
    if (i > 0) n = n[..i];
    if (n.EndsWith("PSMT")) n = n[..^4]; else if (n.EndsWith("MT") && n.Length > 4) n = n[..^2];
    return new string(n.Where(c => char.IsLetterOrDigit(c) || c == ' ').ToArray()) is { Length: > 0 } s ? s : "Arial";
  }
  void Finish(Word w) {
    // Capitals are about 0.7 of a font's size; bw says how long the text is on the page, so that it can be fitted.
    w.E.Pts(new[] { new[] { w.At.X, w.At.Y } }).Set("tx", w.Text.ToString().TrimEnd()).Set("ht", w.Size * 0.716, 2.5).Set("ro", Math.Atan2(w.Along.Y, w.Along.X)).Set("at", 0, 1).Set("st", "PDF " + w.Font).Set("bw", (w.End - w.At).Dot(w.Along));
  }
  void JoinTexts() { foreach (var w in words) Finish(w); }

  // ---- pictures ----
  protected override void RenderXObjectImage(XObjectContentRecord x) => Picture(XObjectFactory.ReadImage(x, PdfScanner, FilterProvider, ResourceStore), x.AppliedTransformation);
  protected override void RenderInlineImage(InlineImage i) => Picture(i, CurrentTransformationMatrix);
  void Picture(IPdfImage im, TransformationMatrix m) {
    if (Off || Pdf.Pictures == "") return;
    P put(double x, double y) { var (a, b) = m.Transform(x, y); return new(a * In, b * In); }
    P a = put(0, 0), b = put(1, 0), c = put(0, 1);
    var frame = new[] { a, b, b + (c - a), c };
    int shows = Shows(frame);
    if (shows < 0 || Math.Abs((b - a).Cross(c - a)) < 1e-12) return;
    Directory.CreateDirectory(Pdf.Pictures);
    string file = Path.Combine(Pdf.Pictures, Pdf.Tag + "-" + ++pictures);
    if (im.IsImageMask) {
      if (!Png.Mask(im, Rgb(GetCurrentState().CurrentNonStrokingColor), file += ".png")) { Lost("picture(s)"); return; }
    } else if (Photo(im) is byte[] jpg) {
      File.WriteAllBytes(file + ".jpg", jpg);
      // What shows of a photo comes as a second picture; Akriti lays the two together.
      if (im.MaskImage != null) Png.Mask(im.MaskImage, (255, 255, 255), file + ".jpg.mask.png");
      file += ".jpg";
    } else if (im.MaskImage != null && Png.Clear(im, file + ".png")) file += ".png";
    else if (im.TryGetPng(out var png)) File.WriteAllBytes(file += ".png", png);
    else {
      if (Environment.GetEnvironmentVariable("AKRITI_DWG_TRACE") != null) Console.Error.WriteLine($"picture {im.WidthInSamples}x{im.HeightInSamples} {im.BitsPerComponent} {im.ColorSpaceDetails?.Type} {im.ImageDictionary}");
      Lost("picture(s)");
      return;
    }
    var e = New("IMAGE", new GrayColor(0), 1, "Images").Pts(new[] { new[] { a.X, a.Y }, new[] { b.X, b.Y }, new[] { c.X, c.Y } }).Set("tx", file).Set("cl", 1);
    if (shows == 0) {
      var u = b - a; var v = c - a;
      double det = u.Cross(v);
      var p = Inside(Area(frame.ToList()) < 0 ? frame.Reverse().ToList() : frame.ToList(), clip);
      if (p.Count < 3) { sheet.E.Remove(e); return; }
      e.Loops.Add(T.Join(p.Select(q => new[] { (q - a).Cross(v) / det, u.Cross(q - a) / det })));
    }
  }
  // A photo as it was put in, when every viewer shows it alike; it may be packed once more.
  static byte[] Photo(IPdfImage im) {
    if (!im.ImageDictionary.TryGet(NameToken.Filter, out var f) && !im.ImageDictionary.TryGet(NameToken.F, out f)) return null;
    var how = (f is ArrayToken a ? a.Data : new[] { f }).OfType<NameToken>().Select(n => n.Data).ToArray();
    if (how.Length == 0 || how[^1] is not ("DCTDecode" or "DCT") || how[..^1].Any(n => n is not ("FlateDecode" or "Fl"))) return null;
    var d = im.RawMemory.ToArray();
    foreach (var _ in how[..^1]) { using var z = new ZLibStream(new MemoryStream(d), CompressionMode.Decompress); using var o = new MemoryStream(); z.CopyTo(o); d = o.ToArray(); }
    return Jpeg(d) ? d : null;
  }
  // Three or one colours in it, which every viewer shows alike.
  static bool Jpeg(ReadOnlySpan<byte> d) {
    if (d.Length < 4 || d[0] != 0xFF || d[1] != 0xD8) return false;
    for (int i = 2; i + 9 < d.Length;) {
      if (d[i] != 0xFF) return false;
      byte k = d[i + 1];
      if (k is >= 0xC0 and <= 0xCF and not 0xC4 and not 0xC8 and not 0xCC) return d[i + 9] is 1 or 3;
      if (k == 0xFF) { ++i; continue; }
      i += 2 + (d[i + 2] << 8 | d[i + 3]);
    }
    return false;
  }
}

static class Png {
  static readonly uint[] table = Enumerable.Range(0, 256).Select(n => { uint c = (uint)n; for (int k = 0; k < 8; ++k) c = (c & 1) != 0 ? 0xEDB88320 ^ (c >> 1) : c >> 1; return c; }).ToArray();
  static void Chunk(Stream o, string tag, byte[] d) {
    var b = Encoding.ASCII.GetBytes(tag).Concat(d).ToArray();
    uint c = 0xFFFFFFFF;
    foreach (var x in b) c = table[(c ^ x) & 255] ^ (c >> 8);
    o.Write(Be(d.Length)); o.Write(b); o.Write(Be((int)(c ^ 0xFFFFFFFF)));
  }
  static byte[] Be(int v) => new[] { (byte)(v >> 24), (byte)(v >> 16), (byte)(v >> 8), (byte)v };
  // One colour where it shows, clear elsewhere.
  public static bool Mask(IPdfImage im, (int r, int g, int b) c, string to) {
    if (!im.TryGetBytesAsMemory(out var m)) return false;
    int w = im.WidthInSamples, h = im.HeightInSamples, row = (w + 7) / 8;
    var d = m.Span;
    bool whole = d.Length >= (long)w * h && d.Length != (long)row * h;
    if (!whole && d.Length < (long)row * h) return false;
    bool flip = im.Decode.Count > 0 && im.Decode[0] == 1;
    var raw = new byte[(long)h * (4 * w + 1)];
    for (int y = 0, p = 0; y < h; ++y) {
      ++p;
      for (int x = 0; x < w; ++x, p += 4) {
        int v = whole ? d[y * w + x] : (d[y * row + x / 8] >> (7 - x % 8) & 1) * 255;
        if (im.IsImageMask) v = (v != 0) == flip ? 255 : 0; else if (flip) v = 255 - v;
        if (v > 0) { raw[p] = (byte)c.r; raw[p + 1] = (byte)c.g; raw[p + 2] = (byte)c.b; raw[p + 3] = (byte)v; }
      }
    }
    Save(to, w, h, raw);
    return true;
  }
  // A picture with a second one that says how much of it shows.
  public static bool Clear(IPdfImage im, string to) {
    int w = im.WidthInSamples, h = im.HeightInSamples;
    var k = im.MaskImage;
    int kw = k.WidthInSamples, kh = k.HeightInSamples;
    if (!im.TryGetBytesAsMemory(out var m) || !k.TryGetBytesAsMemory(out var n) || w < 1 || h < 1 || kw < 1 || kh < 1) return false;
    long size = (long)w * h;
    int parts = m.Length >= 3 * size ? 3 : m.Length >= size ? 1 : 0;
    if (parts == 0) return false;
    var d = m.Span;
    var a = n.Span;
    int bits = (kw + 7) / 8;
    bool bytes = a.Length >= (long)kw * kh;
    if (!bytes && a.Length < (long)bits * kh) return false;
    bool flip = k.Decode.Count > 0 && k.Decode[0] == 1;
    var raw = new byte[(long)h * (4 * w + 1)];
    long p = 0, q = 0;
    for (int y = 0; y < h; ++y) {
      ++p;
      int ky = (int)((long)y * kh / h);
      for (int x = 0; x < w; ++x, p += 4, q += parts) {
        int kx = (int)((long)x * kw / w);
        raw[p] = d[(int)q]; raw[p + 1] = d[(int)(parts == 3 ? q + 1 : q)]; raw[p + 2] = d[(int)(parts == 3 ? q + 2 : q)];
        int v = bytes ? a[ky * kw + kx] : (a[ky * bits + kx / 8] >> (7 - kx % 8) & 1) * 255;
        if (k.IsImageMask) v = (v != 0) == flip ? 255 : 0; else if (flip) v = 255 - v;
        raw[p + 3] = (byte)v;
      }
    }
    Save(to, w, h, raw);
    return true;
  }
  static void Save(string to, int w, int h, byte[] raw) {
    using var o = File.Create(to);
    o.Write(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 });
    Chunk(o, "IHDR", Be(w).Concat(Be(h)).Concat(new byte[] { 8, 6, 0, 0, 0 }).ToArray());
    using var z = new MemoryStream();
    using (var q = new ZLibStream(z, CompressionLevel.Fastest, true)) q.Write(raw);
    Chunk(o, "IDAT", z.ToArray());
    Chunk(o, "IEND", Array.Empty<byte>());
  }
}

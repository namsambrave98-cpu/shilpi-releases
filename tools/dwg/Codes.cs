// Settings of dimensions by the numbers DWG and DXF have for them: 40 is DIMSCALE, 140 DIMTXT ...
using ACadSharp;
using ACadSharp.Tables;
using ACadSharp.Types.Units;
using ACadSharp.XData;
using System.Globalization;
using System.Text;

namespace AkritiDwg;

static class Codes {
  // Those Akriti knows. Handles of arrows and text styles go by name.
  public static readonly HashSet<int> Known = new() { 3, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 71, 72, 73, 74, 75, 76, 77, 78, 140, 141, 142, 143, 144, 146, 147, 170, 171, 174, 179, 271, 272, 273, 275, 277, 278, 290, 340, 341, 343, 344 };
  static string S(double v) => T.Str(v);
  static string S(bool v) => v ? "1" : "0";

  public static string Write(IEnumerable<KeyValuePair<int, string>> c) => string.Join(";", c.OrderBy(k => k.Key).Select(k => k.Key + "=" + k.Value.Replace("%", "%25").Replace(";", "%3B")));
  public static Dictionary<int, string> Read(string s) {
    var d = new Dictionary<int, string>();
    foreach (var q in s.Split(';')) { int i = q.IndexOf('='); if (i > 0 && int.TryParse(q[..i], out int k)) d[k] = q[(i + 1)..].Replace("%3B", ";").Replace("%25", "%"); }
    return d;
  }
  static short Bits(object e) => System.Convert.ToInt16(e, CultureInfo.InvariantCulture);

  public static Dictionary<int, string> Of(DimensionStyle d) {
    var c = new Dictionary<int, string> {
      [3] = string.IsNullOrEmpty(d.Prefix) && string.IsNullOrEmpty(d.Suffix) ? "" : (d.Prefix ?? "") + "<>" + (d.Suffix ?? ""),
      [40] = S(d.ScaleFactor), [41] = S(d.ArrowSize), [42] = S(d.ExtensionLineOffset), [43] = S(d.DimensionLineIncrement), [44] = S(d.ExtensionLineExtension), [45] = S(d.Rounding), [46] = S(d.DimensionLineExtension),
      [47] = S(d.PlusTolerance), [48] = S(d.MinusTolerance), [71] = S(d.GenerateTolerances), [72] = S(d.LimitsGeneration), [73] = S(d.TextInsideHorizontal), [74] = S(d.TextOutsideHorizontal),
      [75] = S(d.SuppressFirstExtensionLine), [76] = S(d.SuppressSecondExtensionLine), [77] = S(Bits(d.TextVerticalAlignment)), [78] = S(Bits(d.ZeroHandling)), [140] = S(d.TextHeight), [141] = S(d.CenterMarkSize), [142] = S(d.TickSize),
      [144] = S(d.LinearScaleFactor), [146] = S(d.ToleranceScaleFactor), [147] = S(d.DimensionLineGap), [170] = S(d.AlternateUnitDimensioning), [174] = S(d.TextInsideExtensions), [179] = S(d.AngularDecimalPlaces),
      [271] = S(d.DecimalPlaces), [272] = S(d.ToleranceDecimalPlaces), [275] = S(Bits(d.AngularUnit)), [277] = S(Bits(d.LinearUnitFormat)), [278] = S((int)d.DecimalSeparator), [290] = S(d.IsExtensionLineLengthFixed),
      [341] = d.LeaderArrow?.Name ?? "", [343] = (d.SeparateArrowBlocks ? d.DimArrow1 : d.ArrowBlock)?.Name ?? "", [344] = (d.SeparateArrowBlocks ? d.DimArrow2 : d.ArrowBlock)?.Name ?? "",
    };
    if (d.AlternateUnitDimensioning) { c[143] = S(d.AlternateUnitScaleFactor); c[171] = S(d.AlternateUnitDecimalPlaces); c[273] = S(Bits(d.AlternateUnitFormat)); }
    if (d.IsExtensionLineLengthFixed) c[49] = S(d.FixedExtensionLineLength);
    if (d.Style != null) c[340] = d.Style.Name;
    return c;
  }

  static bool Alike(string a, string b) => a == b || (double.TryParse(a, NumberStyles.Float, CultureInfo.InvariantCulture, out var x) && double.TryParse(b, NumberStyles.Float, CultureInfo.InvariantCulture, out var y) && Math.Abs(x - y) <= 1e-6 * (1 + Math.Abs(x)));

  // Brings a style to these settings; what is right already is left as it was.
  public static void Apply(CadDocument doc, DimensionStyle d, Dictionary<int, string> c) {
    var was = Of(d);
    bool arrows = false;
    foreach (var (k, v) in c) {
      if (was.TryGetValue(k, out var w) && Alike(w, v)) continue;
      double n = T.Num(v);
      bool on = n != 0;
      switch (k) {
        case 3: { int i = v.IndexOf("<>"); d.Prefix = i < 0 ? "" : v[..i]; d.Suffix = i < 0 ? v : v[(i + 2)..]; break; }
        case 40: if (n > 0) d.ScaleFactor = n; break;
        case 41: d.ArrowSize = n; break;
        case 42: d.ExtensionLineOffset = n; break;
        case 43: d.DimensionLineIncrement = n; break;
        case 44: d.ExtensionLineExtension = n; break;
        case 45: d.Rounding = n; break;
        case 46: d.DimensionLineExtension = n; break;
        case 47: d.PlusTolerance = n; break;
        case 48: d.MinusTolerance = n; break;
        case 49: d.FixedExtensionLineLength = n; break;
        case 71: d.GenerateTolerances = on; break;
        case 72: d.LimitsGeneration = on; break;
        case 73: d.TextInsideHorizontal = on; break;
        case 74: d.TextOutsideHorizontal = on; break;
        case 75: d.SuppressFirstExtensionLine = on; break;
        case 76: d.SuppressSecondExtensionLine = on; break;
        case 77: d.TextVerticalAlignment = (DimensionTextVerticalAlignment)(int)n; break;
        case 78: d.ZeroHandling = (ZeroHandling)(int)n; break;
        case 140: if (n > 0) d.TextHeight = n; break;
        case 141: d.CenterMarkSize = n; break;
        case 142: d.TickSize = n; break;
        case 143: d.AlternateUnitScaleFactor = n; break;
        case 144: if (on) d.LinearScaleFactor = n; break;
        case 146: d.ToleranceScaleFactor = n; break;
        case 147: d.DimensionLineGap = n; break;
        case 170: d.AlternateUnitDimensioning = on; break;
        case 171: d.AlternateUnitDecimalPlaces = (short)n; break;
        case 174: d.TextInsideExtensions = on; break;
        case 179: d.AngularDecimalPlaces = (short)n; break;
        case 271: d.DecimalPlaces = (short)n; break;
        case 272: d.ToleranceDecimalPlaces = (short)n; break;
        case 273: d.AlternateUnitFormat = (LinearUnitFormat)(short)n; break;
        case 275: d.AngularUnit = (AngularUnitFormat)(short)n; break;
        case 277: d.LinearUnitFormat = (LinearUnitFormat)(short)n; break;
        case 278: d.DecimalSeparator = (char)(int)n; break;
        case 290: d.IsExtensionLineLengthFixed = on; break;
        case 340: if (doc.TextStyles.TryGetValue(v, out var ts)) d.Style = ts; break;
        case 341: d.LeaderArrow = Arrow(doc, v); break;
        case 343: case 344: arrows = true; break;
      }
    }
    if (arrows && c.TryGetValue(343, out var one)) {
      var two = c.GetValueOrDefault(344, one);
      d.SeparateArrowBlocks = one != two;
      if (one == two) { d.ArrowBlock = Arrow(doc, one); d.DimArrow1 = d.DimArrow2 = null; }
      else { d.DimArrow1 = Arrow(doc, one); d.DimArrow2 = Arrow(doc, two); }
    }
  }

  // The settings a dimension has on top of its style.
  public static Dictionary<int, string> Own(CadDocument doc, ExtendedData x) {
    var set = new Dictionary<int, string>();
    int at = x.Records.FindIndex(q => q is ExtendedDataString { Value: "DSTYLE" });
    if (at < 0) return set;
    for (int i = at + 1; i + 1 < x.Records.Count; ++i) {
      if (x.Records[i] is ExtendedDataControlString c) { if (c.IsClosing) break; continue; }
      if (x.Records[i] is not ExtendedDataInteger16 code) continue;
      var p = x.Records[++i].RawValue;
      if (p == null) continue;
      if (code.Value is >= 340 and <= 344) {
        CadObject o = null;
        try { o = p as CadObject ?? doc.GetCadObject(System.Convert.ToUInt64(p, CultureInfo.InvariantCulture)); } catch (Exception) { }
        set[code.Value] = o switch { TextStyle s => s.Name, BlockRecord b => b.Name, _ => "" };
      } else set[code.Value] = p is string s ? s : S(System.Convert.ToDouble(p, CultureInfo.InvariantCulture));
    }
    return set;
  }
  // Writes them back, keeping those Akriti doesn't know.
  public static void SetOwn(CadDocument doc, ACadSharp.Entities.Entity e, Dictionary<int, string> now) {
    var rest = new List<ExtendedDataRecord>();
    var keep = new List<ExtendedDataRecord>();
    if (e.ExtendedData.TryGet("ACAD", out var x)) {
      var had = Own(doc, x).Where(k => Known.Contains(k.Key)).ToDictionary(k => k.Key, k => k.Value);
      if (had.Count == now.Count && had.All(k => now.TryGetValue(k.Key, out var v) && Alike(k.Value, v))) return;
      int at = x.Records.FindIndex(q => q is ExtendedDataString { Value: "DSTYLE" });
      if (at < 0) rest.AddRange(x.Records);
      else {
        int end = at + 1;
        for (; end < x.Records.Count; ++end) {
          if (x.Records[end] is ExtendedDataControlString c) { if (c.IsClosing) { ++end; break; } continue; }
          if (x.Records[end] is ExtendedDataInteger16 code && end + 1 < x.Records.Count) { if (!Known.Contains(code.Value)) { keep.Add(x.Records[end]); keep.Add(x.Records[end + 1]); } ++end; }
        }
        rest.AddRange(x.Records.Take(at));
        rest.AddRange(x.Records.Skip(end));
      }
    } else if (now.Count == 0) return;
    var list = new List<ExtendedDataRecord>(rest);
    if (now.Count + keep.Count > 0) {
      list.Add(new ExtendedDataString("DSTYLE"));
      list.Add(ExtendedDataControlString.Open);
      foreach (var (k, v) in now.OrderBy(k => k.Key)) {
        ExtendedDataRecord r;
        if (k is >= 340 and <= 344) {
          ulong h = k == 340 ? (doc.TextStyles.TryGetValue(v, out var ts) ? ts.Handle : 0) : Arrow(doc, v)?.Handle ?? 0;
          if (h == 0 && k == 340) continue;
          r = new ExtendedDataHandle(h);
        } else if (k == 3) r = new ExtendedDataString(v);
        else if (k is < 60 or (>= 140 and < 150)) r = new ExtendedDataReal(T.Num(v));
        else r = new ExtendedDataInteger16((short)T.Num(v));
        list.Add(new ExtendedDataInteger16((short)k));
        list.Add(r);
      }
      list.AddRange(keep);
      list.Add(ExtendedDataControlString.Close);
    }
    if (x != null) { x.Records.Clear(); x.Records.AddRange(list); }
    else if (list.Count > 0) e.ExtendedData.Add("ACAD", new ExtendedData(list));
  }

  // The block of an arrow by its usual name, drawn here when the file has none. Nothing for the ordinary closed one.
  static BlockRecord Arrow(CadDocument doc, string name) {
    if (string.IsNullOrEmpty(name)) return null;
    if (doc.BlockRecords.TryGetValue(name, out var had)) return had;
    var b = new BlockRecord(name);
    void line(double x0, double y0, double x1, double y1) => b.Entities.Add(new ACadSharp.Entities.Line(new CSMath.XYZ(x0, y0, 0), new CSMath.XYZ(x1, y1, 0)) { Color = Color.ByBlock });
    void fill(double w, params double[] p) {
      var l = new ACadSharp.Entities.LwPolyline { IsClosed = true, ConstantWidth = w, Color = Color.ByBlock };
      for (int i = 0; i + 2 < p.Length; i += 3) l.Vertices.Add(new ACadSharp.Entities.LwPolyline.Vertex(new CSMath.XY(p[i], p[i + 1])) { Bulge = p[i + 2] });
      b.Entities.Add(l);
    }
    switch (name.ToLowerInvariant()) {
      case "_open30": { double k = Math.Tan(Math.PI / 12); line(-1, k, 0, 0); line(0, 0, -1, -k); line(-1, 0, 0, 0); break; }
      case "_closedblank": line(0, 0, -1, 1 / 6.0); line(-1, 1 / 6.0, -1, -1 / 6.0); line(-1, -1 / 6.0, 0, 0); break;
      case "_archtick": fill(0.15, -0.5, -0.5, 0, 0.5, 0.5, 0); break;
      case "_dotsmall": fill(0.25, -0.0625 * 2, 0, 1, 0.0625 * 2, 0, 1); break;
      case "_small": b.Entities.Add(new ACadSharp.Entities.Circle { Radius = 0.25, Color = Color.ByBlock }); break;
      case "_boxfilled": b.Entities.Add(new ACadSharp.Entities.Solid { FirstCorner = new CSMath.XYZ(-0.5, 0.5, 0), SecondCorner = new CSMath.XYZ(0.5, 0.5, 0), ThirdCorner = new CSMath.XYZ(-0.5, -0.5, 0), FourthCorner = new CSMath.XYZ(0.5, -0.5, 0), Color = Color.ByBlock }); line(-1, 0, -0.5, 0); break;
      case "_none": break;
      default: return null;
    }
    doc.BlockRecords.Add(b);
    return b;
  }
}

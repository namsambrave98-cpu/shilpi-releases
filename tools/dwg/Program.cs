// akriti-dwg: turns DWG and DXF drawings into Akriti's drawing text and back.
//   akriti-dwg read  <in.dwg|in.dxf>  <out.akd>
//   akriti-dwg write <in.akd> <out.dwg|out.dxf> [original.dwg|dxf]
//   akriti-dwg pages <in.pdf> <out.txt>                        the size of every page, in inches
//   akriti-dwg pdf   <in.pdf> <out.akd> <page> trace|objects <folder for pictures> <start of their names>
// With the original, objects that did not change are left exactly as they were, and
// so is everything Akriti does not show. Remarks for the user go to <out>.txt.
using ACadSharp;
using ACadSharp.Entities;
using ACadSharp.IO;
using System.Text;

namespace AkritiDwg;

static class Program {
  public static CadDocument Load(string path, Dictionary<string, int> notes = null) {
    NotificationEventHandler h = (s, e) => { if (notes != null && e.NotificationType == NotificationType.Error) { var k = e.Message.Length > 120 ? e.Message[..120] : e.Message; notes[k] = notes.GetValueOrDefault(k) + 1; } };
    Reader.Coded = !path.EndsWith(".dxf", StringComparison.OrdinalIgnoreCase);
    return !Reader.Coded ? ReadDxf(path, h) : DwgReader.Read(path, h);
  }
  // Drawings made by cutting machines and small programs often lack the tables every DWG has.
  static CadDocument ReadDxf(string path, NotificationEventHandler h) {
    using var r = Marked(path) is { } text ? new DxfReader(text) : new DxfReader(path);
    r.OnNotification += h;
    r.Configuration.CreateDefaults = true;
    var doc = r.Read();
    // Attributes that name the drawing as their owner still belong to the block they follow.
    foreach (var b in doc.BlockRecords.ToList()) {
      Insert last = null;
      var stray = new List<(Insert, AttributeEntity)>();
      foreach (var e in b.Entities) if (e is Insert i) last = i; else if (e is AttributeEntity a && last != null) stray.Add((last, a)); else if (e is not Seqend) last = null;
      foreach (var (i, a) in stray) { b.Entities.Remove(a); i.Attributes.Add(a); }
      Arc arc = null;
      foreach (var e in b.Entities.ToList()) {
        if (e is Point p && p.Location.Z == 987654321.25) { if (arc != null) arc.Center = new CSMath.XYZ(p.Location.X, p.Location.Y, 0); b.Entities.Remove(p); }
        arc = e as Arc;
      }
      foreach (var e in b.Entities.OfType<Seqend>().ToList()) b.Entities.Remove(e);
    }
    return doc;
  }

  // The DXF of AutoCAD 12, which machines and many small programs still write, does not say which class each value
  // belongs to. The library loses the middle of arcs and the points of dimensions there, so they are put where it finds them.
  const string Middle = "987654321.25";
  static Stream Marked(string path) {
    if (DxfReader.IsBinary(path)) return null;
    var bytes = File.ReadAllBytes(path);
    string s = Encoding.Latin1.GetString(bytes);
    if (s.Contains("AcDbEntity")) return null;
    var lines = s.Split('\n');
    var o = new StringBuilder(s.Length + s.Length / 4);
    var one = new List<(int C, string V)>();
    void put(int c, string v) => o.Append(c).Append('\n').Append(v).Append('\n');
    void flush() {
      if (one.Count == 0) return;
      string t = one[0].V.Trim();
      if (t != "DIMENSION") {
        foreach (var (c, v) in one) put(c, v);
        // The middle of an arc travels in a point behind it, see ReadDxf.
        if (t == "ARC") { put(0, "POINT"); put(8, "0"); foreach (var (c, v) in one) if (c is 10 or 20) put(c, v); put(30, Middle); }
        one.Clear();
        return;
      }
      var left = one.Skip(1).ToList();
      void take(Func<int, bool> f) { foreach (var (c, v) in left.Where(q => f(q.C)).ToList()) put(c, v); left.RemoveAll(q => f(q.C)); }
      put(0, t);
      take(c => c == 5);
      put(100, "AcDbEntity");
      take(c => c is 6 or 8 or 48 or 60 or 62 or 67 or 370 or 420);
      int kind = left.Where(q => q.C == 70).Select(q => int.TryParse(q.V.Trim(), out int k) ? k & 7 : 0).FirstOrDefault();
      put(100, "AcDbDimension");
      take(c => c is 1 or 2 or 3 or 10 or 20 or 30 or 11 or 21 or 31 or 41 or 42 or 51 or 53 or 70 or 71 or 72 or 210 or 220 or 230);
      put(100, kind switch { 2 => "AcDb2LineAngularDimension", 3 => "AcDbDiametricDimension", 4 => "AcDbRadialDimension", 5 => "AcDb3PointAngularDimension", 6 => "AcDbOrdinateDimension", _ => "AcDbAlignedDimension" });
      take(c => c is >= 12 and <= 16 or >= 22 and <= 26 or >= 32 and <= 36 or 40);
      if (kind == 0) put(100, "AcDbRotatedDimension");
      take(c => true);
      one.Clear();
    }
    for (int i = 0; i + 1 < lines.Length; i += 2) {
      if (!int.TryParse(lines[i].Trim(), out int c)) return null;
      if (c == 0) flush();
      one.Add((c, lines[i + 1].TrimEnd('\r')));
    }
    flush();
    return new MemoryStream(Encoding.Latin1.GetBytes(o.ToString()));
  }

  static int Main(string[] a) {
    if (a.Length < 3) { Console.Error.WriteLine("akriti-dwg read <in> <out.akd> | write <in.akd> <out> [original]"); return 2; }
    var remarks = new StringBuilder();
    int code = 0;
    try {
      if (a[0] == "read") {
        var r = new Reader(Load(a[1]));
        File.WriteAllText(a[2], r.Everything(), new UTF8Encoding(false));
        int n = r.Skipped.Values.Sum();
        if (n > 0) remarks.AppendLine($"{n} object(s) are not shown but stay in the file when you save: " + string.Join(", ", r.Skipped.OrderByDescending(x => x.Value).Select(x => $"{x.Value} {x.Key}")) + ".");
      } else if (a[0] == "write") new Writer(Akd.Read(a[1]), a.Length > 3 ? a[3] : null, remarks).Save(a[2]);
      else if (a[0] == "pages") Pdf.Info(a[1], a[2]);
      else if (a[0] == "pdf" && a.Length > 6) { Pdf.Objects = a[4] == "objects"; Pdf.Pictures = a[5]; Pdf.Tag = a[6]; Pdf.Read(a[1], a[2], int.Parse(a[3]), remarks); }
      else code = 2;
    } catch (Exception e) {
      remarks.AppendLine(e is UglyToad.PdfPig.Exceptions.PdfDocumentEncryptedException ? "That PDF is locked with a password." : e.GetType().Name.Contains("NotSupported") ? "This DWG version is not supported." : "The file could not be " + (a[0] == "write" ? "written" : "read") + " (" + e.GetType().Name + ": " + e.Message + ").");
      if (Environment.GetEnvironmentVariable("AKRITI_DWG_TRACE") != null) Console.Error.WriteLine(e);
      code = 1;
    }
    if (remarks.Length > 0) File.WriteAllText(a[2] + ".txt", remarks.ToString(), new UTF8Encoding(false));
    return code;
  }
}

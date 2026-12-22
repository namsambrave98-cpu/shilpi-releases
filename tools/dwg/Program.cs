// akriti-dwg: turns DWG and DXF drawings into Akriti's drawing text and back.
//   akriti-dwg read  <in.dwg|in.dxf>  <out.akd>
//   akriti-dwg write <in.akd> <out.dwg|out.dxf> [original.dwg|dxf]
//   akriti-dwg pages <in.pdf> <out.txt>                        the size of every page, in inches
//   akriti-dwg pdf   <in.pdf> <out.akd> <page> trace|objects <folder for pictures> <start of their names>
// With the original, objects that did not change are left exactly as they were, and
// so is everything Akriti does not show. Remarks for the user go to <out>.txt.
using ACadSharp;
using ACadSharp.IO;
using System.Text;

namespace AkritiDwg;

static class Program {
  public static CadDocument Load(string path, Dictionary<string, int> notes = null) {
    NotificationEventHandler h = (s, e) => { if (notes != null && e.NotificationType == NotificationType.Error) { var k = e.Message.Length > 120 ? e.Message[..120] : e.Message; notes[k] = notes.GetValueOrDefault(k) + 1; } };
    Reader.Coded = !path.EndsWith(".dxf", StringComparison.OrdinalIgnoreCase);
    return !Reader.Coded ? DxfReader.Read(path, h) : DwgReader.Read(path, h);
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

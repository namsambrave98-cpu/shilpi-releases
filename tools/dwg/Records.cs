// The .akd text: one object per line, fields separated by tabs. See core/src/draft/file.cpp.
using System.Globalization;
using System.Text;

namespace AkritiDwg;

sealed class Rec {
  public string Type;
  public Dictionary<string, string> F = new();
  public List<string> Loops = new(), Lines = new();
  public List<string[]> Attribs = new();
  public string Handle => F.GetValueOrDefault("h", "");
  public string Space => F.GetValueOrDefault("sp", "");
  public string S(string k, string d = "") => F.TryGetValue(k, out var v) ? v : d;
  public double N(string k, double d = 0) => F.TryGetValue(k, out var v) ? T.Num(v) : d;
  public int I(string k, int d = 0) => F.TryGetValue(k, out var v) ? (int)T.Num(v) : d;
  public Rec Set(string k, string v, string d = "") { if (v != d && v != null) F[k] = v; return this; }
  public Rec Set(string k, double v, double d = 0) { if (v != d && double.IsFinite(v)) F[k] = T.Str(v); return this; }
  public Rec Pts(IEnumerable<double[]> v) { F["v"] = T.Join(v); return this; }
  public double[][] V => T.Verts(S("v"));

  public void Write(StringBuilder o) {
    o.Append("E\t").Append(Type);
    if (!F.ContainsKey("v")) o.Append("\tv=");
    foreach (var (k, v) in F) o.Append('\t').Append(k).Append('=').Append(T.Esc(v));
    foreach (var l in Loops) o.Append("\tlo=").Append(l);
    foreach (var l in Lines) o.Append("\tpl=").Append(l);
    o.Append('\n');
    foreach (var a in Attribs) o.Append("A\t").AppendJoin('\t', a.Select(T.Esc)).Append('\n');
  }
  // The same object, give or take the last digits.
  public bool Same(Rec r) {
    if (Type != r.Type || Loops.Count != r.Loops.Count || Lines.Count != r.Lines.Count || Attribs.Count != r.Attribs.Count) return false;
    // A curve given only by the points it passes through: Akriti works out the rest itself.
    bool fit = Type == "SPLINE" && (S("v") == "" || r.S("v") == "") && S("ft") != "" && T.Alike(S("ft"), r.S("ft"), "v");
    foreach (var k in F.Keys.Union(r.F.Keys)) {
      if (k is "h" or "gr" or "sp" or "so" or "fd" or "bp" || (k == "ft" && Type == "HATCH")) continue;
      if (Type == "DIMENSION" && k is "oc" or "ov" && S("bl") == r.S("bl")) continue;   // still shown by the picture it came with, so nothing of it changed
      if (fit && (k is "v" or "kn" or "dg" or "wo" or "cl")) continue;
      if (!T.Alike(F.GetValueOrDefault(k), r.F.GetValueOrDefault(k), k)) return false;
    }
    for (int i = 0; i < Loops.Count; ++i) if (!T.Alike(Loops[i], r.Loops[i], "v")) return false;
    for (int i = 0; i < Lines.Count; ++i) if (!T.Alike(Lines[i], r.Lines[i], "v")) return false;
    for (int i = 0; i < Attribs.Count; ++i) for (int j = 0; j < 6; ++j) if (!T.Alike(Attribs[i][j], r.Attribs[i][j], j < 2 ? "rw" : "v")) return false;
    return true;
  }
}

static class T {
  public static string Esc(string s) => s.Replace("\\", "\\\\").Replace("\t", "\\t").Replace("\r", "").Replace("\n", "\\n");
  public static string Unesc(string s) {
    if (!s.Contains('\\')) return s;
    var o = new StringBuilder();
    for (int i = 0; i < s.Length; ++i) if (s[i] == '\\' && i + 1 < s.Length) { char c = s[++i]; o.Append(c == 't' ? '\t' : c == 'n' ? '\n' : c); } else o.Append(s[i]);
    return o.ToString();
  }
  public static double Num(string s) => double.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out var v) && double.IsFinite(v) ? v : 0;
  public static string Str(double v) => (v == 0 ? 0 : v).ToString("R", CultureInfo.InvariantCulture);
  public static string Join(IEnumerable<double[]> v) => string.Join(";", v.Select(q => string.Join(",", q.Select(Str))));
  public static double[][] Verts(string s) => s == "" ? Array.Empty<double[]>() : s.Split(';').Select(q => q.Split(',').Select(Num).ToArray()).ToArray();
  static readonly HashSet<string> words = new() { "la", "lt", "tx", "rw", "st", "pt", "bl", "dm", "oc", "ov" };
  public static bool Alike(string a, string b, string key) {
    if (a == b) return true;
    if (words.Contains(key)) return (a ?? Default(key)).Equals(b ?? Default(key), key is "tx" or "rw" ? StringComparison.Ordinal : StringComparison.OrdinalIgnoreCase);
    a ??= Default(key);
    b ??= Default(key);
    var x = a.Split(';');
    var y = b.Split(';');
    if (x.Length != y.Length) return false;
    for (int i = 0; i < x.Length; ++i) {
      var p = x[i].Split(',').Select(Num).ToArray();
      var q = y[i].Split(',').Select(Num).ToArray();
      for (int j = 0; j < Math.Max(p.Length, q.Length); ++j) {
        double u = j < p.Length ? p[j] : 0, w = j < q.Length ? q[j] : 0;
        if (Math.Abs(u - w) > 1e-9 * (1 + Math.Abs(u) + Math.Abs(w))) return false;
      }
    }
    return true;
  }
  static string Default(string k) => k switch { "la" => "0", "co" => "256", "lt" => "ByLayer", "ls" => "1", "lw" or "tp" => "-1", "a1" => "6.283185307179586", "mj" => "1,0", "ra" => "1", "dg" => "3", "st" => "Standard", "ht" => "2.5", "wf" => "1", "at" => "1", "pt" => "SOLID", "ps" => "1", "sx" => "1", "sy" => "1", "tx" or "rw" or "bl" or "dm" or "oc" or "ov" => "", _ => "0" };
}

sealed class Sheet { public string[] U = Array.Empty<string>(); public List<string[]> L = new(), T = new(), S = new(), D = new(), P = new(), G = new(), C = new(), N = new(), V = new(), M = new(), Y = new(), Q = new(), K = new(), I = new(); public List<(string[] head, List<Rec> es)> B = new(); public List<Rec> E = new(); }

static class Akd {
  public static Sheet Read(string path) {
    var s = new Sheet();
    List<Rec> block = null;
    Rec last = null;
    bool first = true;
    foreach (var line in File.ReadLines(path)) {
      var f = line.Split('\t');
      if (first) { if (f[0] != "AKRITI-DRAWING") throw new InvalidDataException("not an Akriti drawing"); first = false; continue; }
      string[] rest() => f.Skip(1).Select(AkritiDwg.T.Unesc).ToArray();
      switch (f[0]) {
        case "U": s.U = rest(); break;
        case "L": s.L.Add(rest()); break;
        case "T": s.T.Add(rest()); break;
        case "S": s.S.Add(rest()); break;
        case "D": s.D.Add(rest()); break;
        case "P": s.P.Add(rest()); break;
        case "G": s.G.Add(rest()); break;
        case "C": s.C.Add(rest()); break;
        case "N": s.N.Add(rest()); break;
        case "V": s.V.Add(rest()); break;
        case "M": s.M.Add(rest()); break;
        case "Y": s.Y.Add(rest()); break;
        case "Q": s.Q.Add(rest()); break;
        case "K": s.K.Add(rest()); break;
        case "I": s.I.Add(rest()); break;
        case "B": block = new(); s.B.Add((rest(), block)); break;
        case "/B": block = null; last = null; break;
        case "A": last?.Attribs.Add(rest()); break;
        case "E":
          last = new Rec { Type = f[1] };
          foreach (var q in f.Skip(2)) {
            int i = q.IndexOf('=');
            if (i < 1) continue;
            string k = q[..i], v = AkritiDwg.T.Unesc(q[(i + 1)..]);
            if (k == "lo") last.Loops.Add(v); else if (k == "pl") last.Lines.Add(v); else last.F[k] = v;
          }
          (block ?? s.E).Add(last);
          break;
      }
    }
    return s;
  }
}

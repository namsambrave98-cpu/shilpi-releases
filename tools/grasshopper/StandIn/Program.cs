// The stand-in's definition, "Fins": a curve raised by a height, copied a number of times.
//   akriti-gh-standin [--slow ms] [--units m] [--touch seconds]
// --slow makes each solution take that long; --units pretends the Rhino file is in metres;
// --touch moves the height slider on the pretend canvas after some seconds.
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using Rhino.Geometry;

namespace AkritiLink
{
    sealed class StandInHost : Host
    {
        readonly BlockingCollection<Action> ui = new();
        readonly int slow;
        readonly double unit;  // millimetres in one unit of the pretend file
        readonly List<(string id, string name, string path)> open = new() { ("fins-1", "Fins", "") };
        readonly HashSet<string> watched = new();
        HashSet<string> hidden = new();

        double height = 300, gap = 120;
        int count = 5, style;
        bool rails = true;
        string label = "F";
        List<GeometryBase> fill;

        public StandInHost(int slow, double unit)
        {
            this.slow = slow;
            this.unit = unit;
            Start("Stand-in for Rhino");
        }

        public void Loop() { foreach (Action a in ui.GetConsumingEnumerable()) a(); }
        public void TouchHeight(double mm) => Run(() => { height = mm; foreach (string id in watched.ToList()) Report(id); });

        protected override void Run(Action a) => ui.Add(a);
        protected override double MillimetresPerUnit => unit;
        protected override void Connected(bool on) { Console.WriteLine(on ? "connected" : "disconnected"); if (!on) watched.Clear(); }
        protected override IEnumerable<(string id, string name, string path)> Documents() => open;

        protected override string Open(string path)
        {
            var have = open.FirstOrDefault(o => o.path == path);
            if (have.id != null) return have.id;
            string id = "file-" + open.Count;
            open.Add((id, System.IO.Path.GetFileNameWithoutExtension(path), path));
            return id;
        }

        protected override void Watch(string id)
        {
            if (open.All(o => o.id != id)) throw new InvalidOperationException("That definition is no longer open in Grasshopper.");
            watched.Add(id);
            Report(id);
        }

        protected override void Unwatch(string id) { watched.Remove(id); fill = null; }
        protected override void Solve(string id) => Report(id);
        protected override void HideOutputs(string id, HashSet<string> h) { hidden = h; Report(id); }

        protected override void ChangesWaiting(string id)
        {
            var changes = TakeChanges(id);
            if (changes.Count == 0) return;
            foreach (var c in changes)
                switch (c.Input)
                {
                    case "height": height = c.Value ?? height; break;
                    case "gap": gap = c.Value ?? gap; break;
                    case "count": count = (int)(c.Value ?? count); break;
                    case "style": style = c.Choice ?? style; break;
                    case "rails": rails = c.On ?? rails; break;
                    case "label": label = c.Text ?? label; break;
                    case "curve": fill = c.Geometry == true ? c.Items : null; break;
                }
            Console.WriteLine("solve: " + string.Join(", ", changes.Select(c => c.Input)));
            Report(id);
        }

        void Report(string id)
        {
            var watch = Stopwatch.StartNew();
            if (slow > 0) Thread.Sleep(slow);
            var doc = open.First(o => o.id == id);
            var own = new PolylineCurve(new[] { new Point3d(0, 0, 0), new Point3d(400 / unit, 150 / unit, 0), new Point3d(900 / unit, 0, 0) });
            var curves = fill == null ? new List<Curve> { own.ToNurbsCurve() } : fill.OfType<Curve>().ToList();
            var fins = new List<(Brep b, string path, int i)>();
            var lines = new List<(Curve c, string path, int i)>();
            double length = 0;
            for (int branch = 0; branch < curves.Count; branch++)
                for (int i = 0; i < count; i++)
                {
                    Curve low = curves[branch].DuplicateCurve();
                    low.Transform(Transform.Translation(0, i * gap / unit, 0));
                    Curve high = low.DuplicateCurve();
                    high.Transform(Transform.Translation(0, style == 1 ? height / 3 / unit : 0, height / unit));
                    var s = NurbsSurface.CreateRuledSurface(low, high);
                    if (s != null) fins.Add((Brep.CreateFromSurface(s), "{" + branch + "}", i));
                    if (rails) lines.Add((high, "{" + branch + "}", i));
                    length += (low.PointAtEnd - low.PointAtStart).Length * unit;
                }
            SendDefinition(new DefinitionInfo
            {
                Id = id, Name = doc.name, Path = doc.path,
                Inputs =
                {
                    new InputInfo { Id = "curve", Name = "Base curve", Kind = "geometry", Accepts = "curve", Own = fill == null ? 1 : 0 },
                    new InputInfo { Id = "height", Name = "Height", Group = "Fin", Slider = true, Value = height, Min = 10, Max = 1000, Decimals = 1 },
                    new InputInfo { Id = "gap", Name = "Spacing", Group = "Fin", Slider = true, Value = gap, Min = 10, Max = 500, Decimals = 0 },
                    new InputInfo { Id = "count", Name = "Count", Group = "Fin", Kind = "integer", Slider = true, Value = count, Min = 1, Max = 200 },
                    new InputInfo { Id = "style", Name = "Style", Kind = "choice", Choices = new List<string> { "Straight", "Leaning" }, Choice = style },
                    new InputInfo { Id = "rails", Name = "Top rails", Kind = "toggle", On = rails },
                    new InputInfo { Id = "label", Name = "Label", Kind = "text", Text = label }
                },
                Outputs =
                {
                    new OutputInfo { Id = "fins", Name = "Fins", Source = "Extrude", Count = fins.Count, Shown = !hidden.Contains("fins") },
                    new OutputInfo { Id = "tops", Name = "Top rails", Source = "Move", Count = lines.Count, Shown = !hidden.Contains("tops") }
                },
                Other = { "Graph Mapper" }
            });
            var r = new ResultInfo { Id = id, Ms = watch.Elapsed.TotalMilliseconds };
            var pack = new GeometryPack.Builder(unit);
            if (!hidden.Contains("fins")) foreach (var f in fins) pack.Add(f.b, "fins", "Fins", f.path, f.i);
            if (!hidden.Contains("tops")) foreach (var l in lines) pack.Add(l.c, "tops", "Top rails", l.path, l.i);
            r.Counts.Add(("fins", fins.Count));
            r.Counts.Add(("tops", lines.Count));
            r.Values.Add(("Total length", new List<string> { label + " " + length.ToString("0") + " mm" }));
            if (count > 50) r.Notes.Add(("warning", "Series", "More than 50 fins."));
            r.Geometry = pack.ToBytes();
            SendResult(r);
        }
    }

    static class Program
    {
        static int Main(string[] args)
        {
            string Option(string name, string fallback) =>
                Array.IndexOf(args, name) is int i && i >= 0 && i + 1 < args.Length ? args[i + 1] : fallback;
            var host = new StandInHost(int.Parse(Option("--slow", "0")), Option("--units", "mm") == "m" ? 1000 : 1);
            if (int.Parse(Option("--touch", "0")) is int s && s > 0)
                new Timer(_ => host.TouchHeight(555), null, s * 1000, Timeout.Infinite);
            Console.WriteLine("Waiting for Akriti (" + LinkClient.FilePath() + ")");
            host.Loop();
            return 0;
        }
    }
}

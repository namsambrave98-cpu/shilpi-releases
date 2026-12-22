// What Akriti can ask for, in terms any host can answer: Grasshopper in the plug-in, and a
// pretend one in the stand-in. All abstract calls arrive on the host's own (UI) thread.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json.Nodes;

namespace AkritiLink
{
    public sealed class InputInfo
    {
        public string Id, Name, Group = "", Kind = "number", Text = "", Accepts = "";
        public bool Marked, Slider, On;
        public double Value, Min, Max;
        public int Decimals = 3, Choice, Own;
        public List<string> Choices;

        public JsonObject ToJson()
        {
            var j = new JsonObject { ["id"] = Id, ["name"] = Name, ["group"] = Group, ["kind"] = Kind, ["marked"] = Marked };
            switch (Kind)
            {
                case "number":
                case "integer":
                    j["value"] = Json.Finite(Value) ? Value : 0;
                    j["slider"] = Slider;
                    if (Slider)
                    {
                        j["min"] = Json.Finite(Min) ? Min : 0;
                        j["max"] = Json.Finite(Max) ? Max : 0;
                        j["decimals"] = Decimals;
                    }
                    break;
                case "toggle": j["on"] = On; break;
                case "choice":
                    j["choices"] = new JsonArray(Choices.Select(c => (JsonNode)JsonValue.Create(c)).ToArray());
                    j["choice"] = Choice;
                    break;
                case "text": j["text"] = Text; break;
                case "geometry":
                    j["accepts"] = Accepts;
                    j["own"] = Own;
                    break;
            }
            return j;
        }
    }

    public sealed class OutputInfo
    {
        public string Id, Name, Source = "";
        public bool Marked, Shown = true;
        public int Count;
        public JsonObject ToJson() => new JsonObject
        {
            ["id"] = Id, ["name"] = Name, ["source"] = Source, ["marked"] = Marked, ["shown"] = Shown, ["count"] = Count
        };
    }

    public sealed class DefinitionInfo
    {
        public string Id, Name, Path = "";
        public List<InputInfo> Inputs = new();
        public List<OutputInfo> Outputs = new();
        public List<string> Other = new();

        public JsonObject ToJson() => new JsonObject
        {
            ["type"] = "definition", ["id"] = Id, ["name"] = Name, ["path"] = Path,
            ["inputs"] = new JsonArray(Inputs.Select(i => (JsonNode)i.ToJson()).ToArray()),
            ["outputs"] = new JsonArray(Outputs.Select(o => (JsonNode)o.ToJson()).ToArray()),
            ["other"] = new JsonArray(Other.Select(o => (JsonNode)JsonValue.Create(o)).ToArray())
        };
    }

    public sealed class ResultInfo
    {
        public string Id;
        public double Ms;
        public List<(string id, int count)> Counts = new();
        public List<(string level, string where, string text)> Notes = new();
        public List<(string name, List<string> lines)> Values = new();
        public byte[] Geometry;
    }

    /// <summary>One changed input. Exactly the field that fits its kind is set.</summary>
    public sealed class InputChange
    {
        public string Input;
        public double? Value;
        public bool? On;
        public int? Choice;
        public string Text;
        /// <summary>True: take the geometry in Items, which may be none. False: use the definition's own again.</summary>
        public bool? Geometry;
        public List<Rhino.Geometry.GeometryBase> Items = new();
    }

    public abstract class Host : IDisposable
    {
        LinkClient link;
        readonly object gate = new object();
        // Changes that came in while the host was busy solving: only the last one for each input counts.
        readonly Dictionary<string, Dictionary<string, InputChange>> pending = new();
        readonly Dictionary<string, long> pendingSerial = new(), appliedSerial = new();
        readonly Dictionary<string, string> lastDefinition = new();

        protected void Start(string app)
        {
            link = new LinkClient(app, Receive, on => Run(() => Guard(() => { lastDefinition.Clear(); Connected(on); })));
            link.Start();
        }

        public virtual void Dispose() => link?.Dispose();

        // ---- for the host to fill in
        /// <summary>Runs an action on the host's own thread, now or soon.</summary>
        protected abstract void Run(Action a);
        protected abstract double MillimetresPerUnit { get; }
        protected virtual void Connected(bool on) { }
        protected abstract IEnumerable<(string id, string name, string path)> Documents();
        /// <summary>Opens a file and returns its document id. Throws with a sentence for the user.</summary>
        protected abstract string Open(string path);
        protected abstract void Watch(string id);
        protected abstract void Unwatch(string id);
        /// <summary>Changes are waiting: call TakeChanges when the host can solve, then solve.</summary>
        protected abstract void ChangesWaiting(string id);
        protected abstract void HideOutputs(string id, HashSet<string> hidden);
        protected abstract void Solve(string id);

        // ---- for the host to call
        protected List<InputChange> TakeChanges(string id)
        {
            lock (gate)
            {
                if (pendingSerial.TryGetValue(id, out long s)) appliedSerial[id] = s;
                pendingSerial.Remove(id);
                if (!pending.Remove(id, out var d)) return new List<InputChange>();
                return d.Values.ToList();
            }
        }

        protected void SendDocuments() => link?.Send(new JsonObject
        {
            ["type"] = "documents",
            ["list"] = new JsonArray(Documents().Select(d => (JsonNode)new JsonObject
                { ["id"] = d.id, ["name"] = d.name, ["path"] = d.path ?? "" }).ToArray())
        }, slot: "documents");

        /// <summary>Sends the inputs and outputs when they differ from what Akriti has.</summary>
        protected void SendDefinition(DefinitionInfo d)
        {
            var j = d.ToJson();
            string text = j.ToJsonString();
            if (lastDefinition.TryGetValue(d.Id, out string was) && was == text) return;
            lastDefinition[d.Id] = text;
            link?.Send(j, slot: "definition " + d.Id);
        }

        protected void SendResult(ResultInfo r)
        {
            long applied;
            lock (gate) appliedSerial.TryGetValue(r.Id, out applied);
            link?.Send(new JsonObject
            {
                ["type"] = "result", ["id"] = r.Id, ["applied"] = applied, ["ms"] = r.Ms,
                ["counts"] = new JsonArray(r.Counts.Select(c => (JsonNode)new JsonObject { ["id"] = c.id, ["count"] = c.count }).ToArray()),
                ["notes"] = new JsonArray(r.Notes.Select(n => (JsonNode)new JsonObject
                    { ["level"] = n.level, ["where"] = n.where, ["text"] = n.text }).ToArray()),
                ["values"] = new JsonArray(r.Values.Select(v => (JsonNode)new JsonObject
                    { ["name"] = v.name, ["lines"] = new JsonArray(v.lines.Select(l => (JsonNode)JsonValue.Create(l)).ToArray()) }).ToArray())
            }, r.Geometry, "result " + r.Id);
        }

        protected void SendClosed(string id) => link?.Send(new JsonObject { ["type"] = "closed", ["id"] = id });

        protected void SendError(string text, bool open = false) =>
            link?.Send(new JsonObject { ["type"] = "error", ["text"] = text, ["open"] = open });

        // ---- messages from Akriti, on the link's thread
        void Receive(Frame f)
        {
            string type = f.Json.Text("type"), id = f.Json.Text("id");
            if (type == "set")
            {
                List<InputChange> changes;
                try
                {
                    changes = ReadChanges(f);
                }
                catch (Exception e)
                {
                    SendError("Could not read the geometry from Akriti: " + e.Message);
                    return;
                }
                lock (gate)
                {
                    if (!pending.TryGetValue(id, out var d)) pending[id] = d = new();
                    foreach (var c in changes) d[c.Input] = c;
                    pendingSerial[id] = (long)f.Json.Number("serial");
                }
                Run(() => Guard(() => ChangesWaiting(id)));
                return;
            }
            Run(() => Guard(() =>
            {
                switch (type)
                {
                    case "list": SendDocuments(); break;
                    case "open": DoOpen(f.Json.Text("path")); break;
                    case "watch":
                        lastDefinition.Remove(id);
                        lock (gate)
                        {
                            pending.Remove(id);
                            pendingSerial.Remove(id);
                            appliedSerial.Remove(id);
                        }
                        Watch(id);
                        break;
                    case "unwatch": Unwatch(id); break;
                    case "outputs":
                        HideOutputs(id, f.Json.List("hidden").OfType<JsonValue>()
                            .Select(v => v.TryGetValue(out string s) ? s : "").ToHashSet());
                        break;
                    case "solve": Solve(id); break;
                }
            }));
        }

        void DoOpen(string path)
        {
            string ext = System.IO.Path.GetExtension(path).ToLowerInvariant();
            try
            {
                if (ext != ".gh" && ext != ".ghx") throw new InvalidOperationException("Only .gh and .ghx files can be opened this way.");
                if (!System.IO.File.Exists(path)) throw new InvalidOperationException("The file is not there: " + path);
                link?.Send(new JsonObject { ["type"] = "opened", ["id"] = Open(path) });
                SendDocuments();
            }
            catch (Exception e)
            {
                SendError(e.Message, true);
            }
        }

        void Guard(Action a)
        {
            try { a(); }
            catch (Exception e) { SendError(e.Message); }
        }

        List<InputChange> ReadChanges(Frame f)
        {
            var list = new List<InputChange>();
            foreach (var n in f.Json.List("inputs"))
            {
                var c = new InputChange { Input = n.Text("input") };
                if (n.Has("value")) c.Value = n.Number("value");
                else if (n.Has("on")) c.On = n.Flag("on");
                else if (n.Has("choice")) c.Choice = (int)n.Number("choice");
                else if (n.Has("text")) c.Text = n.Text("text");
                else c.Geometry = n.Flag("geometry");
                list.Add(c);
            }
            if (f.Bytes.Length > 0)
                foreach (var (key, geometry) in GeometryPack.Unpack(f.Bytes, MillimetresPerUnit))
                    list.FirstOrDefault(c => c.Input == key)?.Items.Add(geometry);
            return list;
        }
    }
}

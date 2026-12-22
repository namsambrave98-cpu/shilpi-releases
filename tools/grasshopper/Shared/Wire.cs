// The connection to Akriti: frames of JSON with an optional block of bytes, over 127.0.0.1.
// The same code runs in the Grasshopper plug-in and in the stand-in used for tests.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;

namespace AkritiLink
{
    public sealed class Frame
    {
        public JsonObject Json;
        public byte[] Bytes = Array.Empty<byte>();
    }

    public static class Wire
    {
        public const int Protocol = 1;
        const int MaxJson = 64 << 20;
        const int MaxBytes = 1 << 30;

        public static void Write(Stream s, JsonObject json, byte[] bytes)
        {
            byte[] text = Encoding.UTF8.GetBytes(json.ToJsonString());
            bytes ??= Array.Empty<byte>();
            if (text.Length > MaxJson || bytes.Length > MaxBytes)
                throw new InvalidDataException("The result is too large to send.");
            var head = new byte[12];
            Encoding.ASCII.GetBytes("AKL1", 0, 4, head, 0);
            Put(head, 4, text.Length);
            Put(head, 8, bytes.Length);
            s.Write(head, 0, 12);
            s.Write(text, 0, text.Length);
            if (bytes.Length > 0) s.Write(bytes, 0, bytes.Length);
            s.Flush();
        }

        /// <summary>The next frame, or null when the other side closed.</summary>
        public static Frame Read(Stream s, int limit = int.MaxValue)
        {
            var head = new byte[12];
            if (!Fill(s, head)) return null;
            if (head[0] != 'A' || head[1] != 'K' || head[2] != 'L' || head[3] != '1')
                throw new InvalidDataException("Not Akriti.");
            long nj = Get(head, 4), nb = Get(head, 8);
            if (nj > MaxJson || nb > MaxBytes || nj + nb > limit) throw new InvalidDataException("Frame too large.");
            var text = new byte[nj];
            var bytes = new byte[nb];
            if (!Fill(s, text) || !Fill(s, bytes)) return null;
            return new Frame { Json = JsonNode.Parse(text) as JsonObject ?? new JsonObject(), Bytes = bytes };
        }

        static bool Fill(Stream s, byte[] b)
        {
            int at = 0;
            while (at < b.Length)
            {
                int n = s.Read(b, at, b.Length - at);
                if (n <= 0) return false;
                at += n;
            }
            return true;
        }

        static void Put(byte[] b, int at, int v)
        {
            for (int i = 0; i < 4; i++) b[at + i] = (byte)(v >> (8 * i));
        }

        static long Get(byte[] b, int at) => b[at] | (long)b[at + 1] << 8 | (long)b[at + 2] << 16 | (long)b[at + 3] << 24;
    }

    /// <summary>Reads values from a message without trusting its shape.</summary>
    public static class Json
    {
        public static string Text(this JsonNode n, string key) =>
            Value(n, key) is JsonValue v && v.TryGetValue(out string s) ? s : "";
        public static double Number(this JsonNode n, string key, double fallback = 0) =>
            Value(n, key) is JsonValue v && v.TryGetValue(out double d) ? d : fallback;
        public static bool Flag(this JsonNode n, string key) =>
            Value(n, key) is JsonValue v && v.TryGetValue(out bool b) && b;
        public static IEnumerable<JsonNode> List(this JsonNode n, string key) =>
            Value(n, key) is JsonArray a ? a.Where(x => x != null) : Enumerable.Empty<JsonNode>();
        public static bool Has(this JsonNode n, string key) => Value(n, key) != null;
        static JsonNode Value(JsonNode n, string key) => n is JsonObject o && o.TryGetPropertyValue(key, out var v) ? v : null;
        public static bool Finite(double d) => !double.IsNaN(d) && !double.IsInfinity(d);
    }

    /// <summary>
    /// Looks for Akriti and stays connected to it. Akriti writes a small file in this user's own
    /// profile folder saying which local port it listens on, with a key made fresh at each start.
    /// Messages arrive on a background thread.
    /// </summary>
    public sealed class LinkClient : IDisposable
    {
        readonly string app;
        readonly Action<Frame> received;
        readonly Action<bool> connectedChanged;
        readonly Thread finder, writer;
        readonly object gate = new object();
        readonly LinkedList<(string slot, JsonObject json, byte[] bytes)> queue = new();
        volatile bool stopping;
        NetworkStream stream;
        TcpClient client;

        public LinkClient(string app, Action<Frame> received, Action<bool> connectedChanged)
        {
            this.app = app;
            this.received = received;
            this.connectedChanged = connectedChanged;
            finder = new Thread(FindLoop) { IsBackground = true, Name = "Akriti link" };
            writer = new Thread(WriteLoop) { IsBackground = true, Name = "Akriti link out" };
        }

        public void Start()
        {
            finder.Start();
            writer.Start();
        }

        public bool Connected { get { lock (gate) return stream != null; } }

        /// <summary>
        /// Queues a message. One with a slot takes the place of an earlier one in the same slot that has
        /// not gone out yet, so a slow reader gets the latest result and not a line of old ones.
        /// </summary>
        public void Send(JsonObject json, byte[] bytes = null, string slot = null)
        {
            lock (gate)
            {
                if (stream == null) return;
                if (slot != null)
                    for (var n = queue.First; n != null;)
                    {
                        var next = n.Next;
                        if (n.Value.slot == slot) queue.Remove(n);
                        n = next;
                    }
                queue.AddLast((slot, json, bytes));
                Monitor.PulseAll(gate);
            }
        }

        public static string FilePath()
        {
            string home = Environment.GetEnvironmentVariable("AKRITI_HOME");
            if (string.IsNullOrEmpty(home))
            {
                string local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
                home = Path.Combine(local, OperatingSystem.IsWindows() ? "Akriti" : "akriti");
            }
            return Path.Combine(home, "grasshopper-link.json");
        }

        void FindLoop()
        {
            while (!stopping)
            {
                try
                {
                    if (Connect()) ReadLoop();
                }
                catch (Exception e) when (e is IOException || e is SocketException || e is InvalidDataException ||
                                          e is JsonException || e is ObjectDisposedException || e is UnauthorizedAccessException)
                {
                    // Akriti closed or is not there: look again below.
                }
                Drop();
                for (int i = 0; i < 10 && !stopping; i++) Thread.Sleep(100);
            }
        }

        bool Connect()
        {
            string path = FilePath();
            if (!File.Exists(path)) return false;
            JsonNode info = JsonNode.Parse(File.ReadAllText(path));
            int port = (int)info.Number("port");
            string key = info.Text("key"), reply = info.Text("reply");
            if (port <= 0 || port > 65535 || key.Length < 32 || reply.Length < 32) return false;
            var c = new TcpClient(AddressFamily.InterNetwork) { NoDelay = true };
            try
            {
                c.Connect(IPAddress.Loopback, port);
                var s = c.GetStream();
                s.ReadTimeout = 3000;
                Wire.Write(s, new JsonObject
                {
                    ["type"] = "hello", ["key"] = key, ["protocol"] = Wire.Protocol, ["app"] = app,
                    ["plugin"] = typeof(LinkClient).Assembly.GetName().Version?.ToString(3)
                }, null);
                // Whoever answers must know the second key, or it is not the Akriti that wrote the file.
                Frame f = Wire.Read(s, 4096);
                if (f == null || f.Json.Text("type") != "welcome" || f.Json.Text("key") != reply)
                {
                    c.Dispose();
                    return false;
                }
                s.ReadTimeout = Timeout.Infinite;
                lock (gate)
                {
                    client = c;
                    stream = s;
                    queue.Clear();
                }
                connectedChanged(true);
                return true;
            }
            catch
            {
                c.Dispose();
                throw;
            }
        }

        void ReadLoop()
        {
            NetworkStream s;
            lock (gate) s = stream;
            while (!stopping && s != null)
            {
                Frame f = Wire.Read(s);
                if (f == null) return;
                received(f);
            }
        }

        void WriteLoop()
        {
            while (!stopping)
            {
                NetworkStream s;
                (string slot, JsonObject json, byte[] bytes) item;
                lock (gate)
                {
                    while (!stopping && (stream == null || queue.Count == 0)) Monitor.Wait(gate, 1000);
                    if (stopping) return;
                    s = stream;
                    item = queue.First.Value;
                    queue.RemoveFirst();
                }
                try
                {
                    Wire.Write(s, item.json, item.bytes);
                }
                catch (Exception e) when (e is IOException || e is ObjectDisposedException)
                {
                    Drop();
                }
                catch (InvalidDataException e)
                {
                    Send(new JsonObject { ["type"] = "error", ["text"] = e.Message });
                }
            }
        }

        void Drop()
        {
            bool was;
            lock (gate)
            {
                was = stream != null;
                stream = null;
                client?.Dispose();
                client = null;
                queue.Clear();
            }
            if (was) connectedChanged(false);
        }

        public void Dispose()
        {
            stopping = true;
            Drop();
            lock (gate) Monitor.PulseAll(gate);
        }
    }
}

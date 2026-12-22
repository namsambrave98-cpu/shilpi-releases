// Geometry to and from Akriti, as .3dm data in memory. Exact both ways: curves, surfaces and
// trimmed polysurfaces travel as Rhino writes them to a file.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using Rhino;
using Rhino.DocObjects;
using Rhino.FileIO;
using Rhino.Geometry;

namespace AkritiLink
{
    public static class GeometryPack
    {
        /// <summary>Rhino 8 files: Akriti's openNURBS and every Rhino from 8 on can read them.</summary>
        const int Version = 8;

        public sealed class Builder
        {
            readonly File3dm file = new File3dm();
            readonly double scale;
            public int Count { get; private set; }

            public Builder(double millimetresPerUnit)
            {
                scale = millimetresPerUnit;
                file.Settings.ModelUnitSystem = UnitSystem.Millimeters;
                file.Settings.ModelAbsoluteTolerance = 0.001;
            }

            public void Add(GeometryBase g, string output, string name, string path, int index)
            {
                if (scale != 1.0)
                {
                    g = g.Duplicate();
                    g.Transform(Transform.Scale(Point3d.Origin, scale));
                }
                var a = new ObjectAttributes { Name = name };
                a.SetUserString("akriti.output", output);
                a.SetUserString("akriti.path", path);
                a.SetUserString("akriti.index", index.ToString(CultureInfo.InvariantCulture));
                file.Objects.Add(g, a);
                Count++;
            }

            public byte[] ToBytes()
            {
                // No display meshes: Akriti makes its own.
                var options = new File3dmWriteOptions { Version = Version };
                const ObjectType shapes = ObjectType.Brep | ObjectType.Extrusion | ObjectType.SubD | ObjectType.Mesh;
                options.EnableRenderMeshes(shapes, false);
                options.EnableAnalysisMeshes(shapes, false);
                return file.ToByteArray(options);
            }
        }

        /// <summary>The objects Akriti sent, each with the input it is for, in order.</summary>
        public static List<(string input, GeometryBase geometry)> Unpack(byte[] bytes, double millimetresPerUnit)
        {
            using File3dm file = File3dm.FromByteArray(bytes) ?? throw new InvalidDataException("the data is not a .3dm");
            var items = new List<(string input, int index, GeometryBase geometry)>();
            foreach (File3dmObject o in file.Objects)
            {
                if (o.Geometry == null) continue;
                string input = o.Attributes.GetUserString("akriti.input");
                if (string.IsNullOrEmpty(input)) continue;
                int.TryParse(o.Attributes.GetUserString("akriti.index"), NumberStyles.Integer, CultureInfo.InvariantCulture, out int index);
                GeometryBase g = o.Geometry.Duplicate();
                if (millimetresPerUnit != 1.0) g.Transform(Transform.Scale(Point3d.Origin, 1.0 / millimetresPerUnit));
                items.Add((input, index, g));
            }
            return items.OrderBy(i => i.index).Select(i => (i.input, i.geometry)).ToList();
        }
    }
}

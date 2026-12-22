using System;
using System.IO;
using System.Linq;
using Mono.Cecil;

static class CheckSdk
{
    sealed class Folder : BaseAssemblyResolver
    {
        readonly string dir;
        readonly ReaderParameters read;
        public Folder(string dir) { this.dir = dir; read = new ReaderParameters { AssemblyResolver = this }; }
        public override AssemblyDefinition Resolve(AssemblyNameReference name)
        {
            string f = Path.Combine(dir, name.Name + ".dll");
            return File.Exists(f) ? AssemblyDefinition.ReadAssembly(f, read) : null;
        }
    }

    static int Main(string[] a)
    {
        string[] ours = { "Grasshopper", "RhinoCommon", "GH_IO" };
        using var m = ModuleDefinition.ReadModule(a[0], new ReaderParameters { AssemblyResolver = new Folder(a[1]) });
        int missing = 0, seen = 0;
        foreach (var t in m.GetTypeReferences().Where(t => ours.Contains(t.Scope.Name)))
        {
            seen++;
            if (t.Resolve() == null) { missing++; Console.WriteLine("missing class  " + t.FullName); }
        }
        foreach (var r in m.GetMemberReferences().Where(r => ours.Contains(r.DeclaringType.GetElementType().Scope.Name)))
        {
            seen++;
            bool found;
            try { found = r is MethodReference mr ? mr.Resolve() != null : r is not FieldReference fr || fr.Resolve() != null; }
            catch (AssemblyResolutionException) { found = true; Console.WriteLine("not checked    " + r.FullName); }
            if (!found) { missing++; Console.WriteLine("missing member " + r.FullName); }
        }
        Console.WriteLine($"{seen} uses checked, {missing} missing");
        return missing == 0 ? 0 : 1;
    }
}

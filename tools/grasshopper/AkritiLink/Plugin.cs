// Loads with Grasshopper and starts looking for Akriti. Adds nothing to the component tabs.
using System;
using Grasshopper.Kernel;

namespace AkritiLink
{
    public class AkritiLinkInfo : GH_AssemblyInfo
    {
        public override string Name => "Akriti link";
        public override string Description => "Lets Akriti, on this computer, use the definitions open in Grasshopper.";
        public override Guid Id => new Guid("5d8f3c0e-6b0a-4c55-9d3b-0f3f0a6f7a11");
        public override string AuthorName => "Akriti";
        public override string AuthorContact => "";
        public override string Version => typeof(AkritiLinkInfo).Assembly.GetName().Version?.ToString(3) ?? "";
        public override GH_LibraryLicense License => GH_LibraryLicense.opensource;
    }

    public class AkritiLinkLoader : GH_AssemblyPriority
    {
        static GrasshopperHost host;

        public override GH_LoadingInstruction PriorityLoad()
        {
            // A headless Rhino (Rhino.Compute, Rhino.Inside, tests) has nobody at the screen: stay out of it.
            if (host == null && !Rhino.RhinoApp.IsRunningHeadless)
                host = new GrasshopperHost();
            return GH_LoadingInstruction.Proceed;
        }
    }
}

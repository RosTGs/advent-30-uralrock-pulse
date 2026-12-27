using UnrealBuildTool;
public class Pulse : ModuleRules
{
    public Pulse(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.NoPCHs;
        bUseUnity = false;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "InputCore" });
        PrivateDependencyModuleNames.AddRange(new[] { "Slate", "SlateCore", "ApplicationCore", "Json", "ImageCore", "RenderCore", "RHI" });
        PublicSystemLibraries.AddRange(new [] { "ole32.lib", "Comdlg32.lib", "mfplat.lib", "mfreadwrite.lib", "mfuuid.lib", "Shlwapi.lib", "winmm.lib" });
    }
}

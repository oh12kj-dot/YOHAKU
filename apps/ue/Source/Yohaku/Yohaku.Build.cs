using UnrealBuildTool;
public class Yohaku : ModuleRules {
    public Yohaku(ReadOnlyTargetRules Target) : base(Target) {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "InputCore", "YohakuCore" });
        PrivateDependencyModuleNames.AddRange(new[] { "Slate", "SlateCore", "Json", "ApplicationCore", "RenderCore", "ProceduralMeshComponent", "ImageWrapper", "GeometryCore", "WebBrowser" });
        if (Target.bBuildEditor) PrivateDependencyModuleNames.AddRange(new[] { "MeshDescription", "StaticMeshDescription" });
        if (Target.Platform == UnrealTargetPlatform.Win64) PublicSystemLibraries.AddRange(new[] { "winhttp.lib", "user32.lib", "shell32.lib", "comdlg32.lib" });
    }
}

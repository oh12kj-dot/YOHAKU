using UnrealBuildTool;

public class YohakuLoading : ModuleRules
{
    public YohakuLoading(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "MoviePlayer", "Slate", "SlateCore" });
    }
}

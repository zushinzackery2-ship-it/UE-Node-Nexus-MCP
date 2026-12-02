using UnrealBuildTool;

public class NexusCppProbeEditorTarget : TargetRules
{
    public NexusCppProbeEditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_8;
        ExtraModuleNames.Add("NexusCppProbe");
    }
}

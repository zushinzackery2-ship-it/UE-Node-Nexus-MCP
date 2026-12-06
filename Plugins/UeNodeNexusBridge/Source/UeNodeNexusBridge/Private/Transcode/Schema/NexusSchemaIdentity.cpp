#include "NexusSchema.h"

#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "ProjectDescriptor.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Modules/ModuleManager.h"
#include "UeNodeNexusBridgeBuildInfo.h"
#include "UeNodeNexusBridgeTranscodeApi.h"
#include "UeNodeNexusCollaboration.h"
#include "UObject/UObjectGlobals.h"

namespace UeNodeNexusBridge::Transcode
{
namespace
{
struct FSchemaIdentity
{
    FString Key;
    TSharedPtr<FJsonObject> Environment;
    TArray<FString> Stamps;
    uint64 Generation = 0;
};

FSchemaIdentity CachedIdentity;
TAtomic<uint64> EnvironmentGeneration{1};
TAtomic<uint64> ReloadGeneration{0};
uint64 LastTypeGeneration = 0;
FString TypeIdentity = TEXT("base");
FDelegateHandle ReloadHandle;
FDelegateHandle ModuleHandle;
const TCHAR* ConfigNames[] =
{
    TEXT("DefaultEngine.ini"), TEXT("DefaultGame.ini"), TEXT("DefaultEditor.ini"), TEXT("DefaultInput.ini")
};

FString Fingerprint(const FString& File)
{
    return IFileManager::Get().FileExists(*File) ? LexToString(FMD5Hash::HashFile(*File)) : TEXT("absent");
}

FString FileStamp(const FString& File)
{
    const FFileStatData Stat = IFileManager::Get().GetStatData(*File);
    return File + TEXT(":") + Stat.ModificationTime.ToIso8601() + TEXT(":") + LexToString(Stat.FileSize);
}

FString InputStamp(const FString& File)
{
    const FFileStatData Stat = IFileManager::Get().GetStatData(*File);
    return LexToString(Stat.ModificationTime.GetTicks()) + TEXT(":") + LexToString(Stat.FileSize);
}

FString SchemaProjectId()
{
    FString ProjectId;
    GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectID"), ProjectId, GGameIni);
    return ProjectId;
}

TSharedPtr<FJsonObject> BuildSchemaEnvironment(const FString& ProjectFile, const FString& ProjectId)
{
    const auto Result = MakeShared<FJsonObject>();
    Result->SetStringField(TEXT("project_id"), ProjectId.IsEmpty() ? FMD5::HashAnsiString(*ProjectFile.ToLower()) : ProjectId);
    Result->SetStringField(TEXT("project_file"), ProjectFile);
    Result->SetStringField(TEXT("project_definition"), Fingerprint(ProjectFile));
    Result->SetStringField(TEXT("engine_version"), FEngineVersion::Current().ToString());
    Result->SetStringField(TEXT("engine_build"), Fingerprint(FPaths::EngineDir() / TEXT("Build/Build.version")));
    Result->SetStringField(TEXT("engine_modules"), Fingerprint(FPaths::EngineDir() / TEXT("Binaries/Win64/UnrealEditor.modules")));
    Result->SetObjectField(TEXT("bridge_builds"), BridgeBuildIdentities());
    Result->SetNumberField(TEXT("bridge_contract"), NEXUS_CONTRACT_VERSION);
    Result->SetStringField(TEXT("native_type_generation"), TypeIdentity);
    TArray<FString> Plugins;
    TSet<FName> ModuleNames;
    for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
    {
        Plugins.Add(Plugin->GetName() + TEXT(":") + Fingerprint(Plugin->GetDescriptorFileName()));
        for (const FModuleDescriptor& Module : Plugin->GetDescriptor().Modules)
        {
            ModuleNames.Add(Module.Name);
        }
    }
    Plugins.Sort();
    TArray<TSharedPtr<FJsonValue>> PluginRows;
    for (const FString& Plugin : Plugins)
    {
        PluginRows.Add(MakeShared<FJsonValueString>(Plugin));
    }
    Result->SetArrayField(TEXT("plugins"), PluginRows);
    if (const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject())
    {
        for (const FModuleDescriptor& Module : Project->Modules)
        {
            ModuleNames.Add(Module.Name);
        }
    }
    TArray<FName> Modules = ModuleNames.Array();
    Modules.Sort(FNameLexicalLess());
    TArray<TSharedPtr<FJsonValue>> ModuleRows;
    for (const FName Module : Modules)
    {
        FString File;
        FModuleStatus Status;
        if (FModuleManager::Get().QueryModule(Module, Status))
        {
            File = Status.FilePath;
        }
        else
        {
            FModuleManager::Get().ModuleExists(*Module.ToString(), &File);
        }
        if (!File.IsEmpty())
        {
            File = FPaths::ConvertRelativePathToFull(File);
            FPaths::NormalizeFilename(File);
        }
        const FString Stamp = Module.ToString() + TEXT(":") + FileStamp(File);
        ModuleRows.Add(MakeShared<FJsonValueString>(Stamp));
    }
    Result->SetArrayField(TEXT("modules"), ModuleRows);
    const auto Config = MakeShared<FJsonObject>();
    for (const TCHAR* Name : ConfigNames)
    {
        Config->SetStringField(Name, Fingerprint(FPaths::ProjectConfigDir() / Name));
    }
    Result->SetObjectField(TEXT("configuration"), Config);
    return Result;
}

const FSchemaIdentity& GetSchemaIdentity()
{
    check(IsInGameThread());
    FString ProjectFile = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
    FPaths::NormalizeFilename(ProjectFile);
    const FString ProjectId = SchemaProjectId();
    TArray<FString> Stamps{ProjectFile, InputStamp(ProjectFile), ProjectId};
    for (const TCHAR* Name : ConfigNames)
    {
        Stamps.Add(InputStamp(FPaths::ProjectConfigDir() / Name));
    }
    const uint64 Generation = EnvironmentGeneration.Load();
    const uint64 Reload = ReloadGeneration.Load();
    if (CachedIdentity.Generation == Generation && CachedIdentity.Stamps == Stamps)
    {
        return CachedIdentity;
    }
    if (LastTypeGeneration != Reload)
    {
        TypeIdentity = FGuid::NewGuid().ToString(EGuidFormats::Digits);
        LastTypeGeneration = Reload;
    }
    auto Environment = BuildSchemaEnvironment(ProjectFile, ProjectId);
    FString Key = FString::Printf(TEXT("%s-%s"), *FEngineVersion::Current().ToString(EVersionComponent::Patch),
        *Collaboration::ContentDigest(Environment).Left(24));
    CachedIdentity = {MoveTemp(Key), MoveTemp(Environment), MoveTemp(Stamps), Generation};
    return CachedIdentity;
}
}

void InvalidateSchemaIdentity()
{
    ++EnvironmentGeneration;
}

void StartSchemaIdentity()
{
    ReloadHandle = FCoreUObjectDelegates::ReloadCompleteDelegate.AddLambda([](EReloadCompleteReason)
    {
        ++ReloadGeneration;
        InvalidateSchemaIdentity();
    });
    ModuleHandle = FModuleManager::Get().OnModulesChanged().AddLambda([](FName, EModuleChangeReason)
    {
        InvalidateSchemaIdentity();
    });
}

void StopSchemaIdentity()
{
    FCoreUObjectDelegates::ReloadCompleteDelegate.Remove(ReloadHandle);
    FModuleManager::Get().OnModulesChanged().Remove(ModuleHandle);
    CachedIdentity = FSchemaIdentity();
}

TSharedPtr<FJsonObject> SchemaEnvironment(FString* OutKey)
{
    const auto& Identity = GetSchemaIdentity();
    if (OutKey)
    {
        *OutKey = Identity.Key;
    }
    return Identity.Environment;
}

FString SchemaKey()
{
    return GetSchemaIdentity().Key;
}
}

#include "UeNodeNexusBridgeOperations.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Level.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UeNodeNexusBridgeJson.h"
#include "UeNodeNexusBridgeTranscodeApi.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace UeNodeNexusBridge
{
namespace
{
void AddExternalPackages(const FString& Map, TSet<FString>& ExternalRoots, TSet<FName>& Seen, TArray<FName>& Packages)
{
    TArray<FString> Roots = ULevel::GetExternalActorsPaths(Map);
    Roots.Append(ULevel::GetExternalObjectsPaths(Map));
    for (const FString& Root : Roots)
    {
        if (ExternalRoots.Contains(Root))
        {
            continue;
        }
        ExternalRoots.Add(Root);
        FString Folder;
        if (!FPackageName::TryConvertLongPackageNameToFilename(Root, Folder) || Folder.IsEmpty())
        {
            continue;
        }
        TArray<FString> Files;
        IFileManager::Get().FindFilesRecursive(Files, *Folder, TEXT("*.uasset"), true, false);
        for (const FString& File : Files)
        {
            FString Name;
            if (FPackageName::TryConvertFilenameToLongPackageName(File, Name))
            {
                const FName Package(*Name);
                if (!Seen.Contains(Package))
                {
                    Seen.Add(Package);
                    Packages.Add(Package);
                }
            }
        }
    }
}

TArray<TSharedPtr<FJsonValue>> DirtyExternalPackages(const TSet<FString>& ExternalRoots)
{
    TArray<TSharedPtr<FJsonValue>> Dirty;
    if (ExternalRoots.IsEmpty())
    {
        return Dirty;
    }
    for (TObjectIterator<UPackage> It; It; ++It)
    {
        if (!It->IsDirty())
        {
            continue;
        }
        const FString Name = It->GetName();
        for (const FString& Root : ExternalRoots)
        {
            if (FPaths::IsUnderDirectory(Name, Root))
            {
                Dirty.Add(MakeShared<FJsonValueString>(Name));
                break;
            }
        }
    }
    return Dirty;
}

TArray<TSharedPtr<FJsonValue>> SnapshotPackageFiles(const FString& BaseFile, const FString& Project)
{
    TArray<TSharedPtr<FJsonValue>> Result;
    for (const FString& Extension : {FPaths::GetExtension(BaseFile, true), FString(TEXT(".uexp")),
        FString(TEXT(".ubulk")), FString(TEXT(".uptnl")), FString(TEXT(".m.ubulk"))})
    {
        FString File = FPaths::ConvertRelativePathToFull(FPaths::ChangeExtension(BaseFile, Extension));
        if (IFileManager::Get().FileExists(*File) && FPaths::IsUnderDirectory(File, Project)
            && FPaths::MakePathRelativeTo(File, *Project))
        {
            FPaths::NormalizeFilename(File);
            Result.Add(MakeShared<FJsonValueString>(File));
        }
    }
    return Result;
}
}

TSharedPtr<FJsonObject> HandleLevelSnapshotManifest(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    FString Map;
    if (!Payload->TryGetStringField(TEXT("map_path"), Map))
    {
        return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("map_path must name a saved project map"));
    }
    Map = FPackageName::ObjectPathToPackageName(Map);
    FString MapFile;
    if (!FPackageName::IsValidLongPackageName(Map) || !Transcode::IsProjectContentPackage(Map)
        || !FPackageName::DoesPackageExist(Map, &MapFile)
        || FPaths::GetExtension(MapFile, true) != FPackageName::GetMapPackageExtension())
    {
        return MakeOperationError(Operation, RequestId, TEXT("snapshot_map_missing"), TEXT("map_path must name a saved project map"));
    }
    auto& Registry = FAssetRegistryModule::GetRegistry();
    if (Registry.IsLoadingAssets())
    {
        return MakeOperationError(Operation, RequestId, TEXT("snapshot_registry_loading"), TEXT("asset registry must finish discovery before resolving a saved map"));
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<TSharedPtr<FJsonValue>> PackageRows;
    TSet<FName> Seen{FName(*Map)};
    TArray<FName> Packages{FName(*Map)};
    TSet<FString> ExternalRoots;
    for (int32 Index = 0; Index < Packages.Num(); ++Index)
    {
        const FName Package = Packages[Index];
        const FString Name = Package.ToString();
        FString File;
        if (!FPackageName::DoesPackageExist(Name, &File))
        {
            auto Details = MakeShared<FJsonObject>();
            Details->SetStringField(TEXT("package"), Name);
            return MakeOperationError(Operation, RequestId, TEXT("snapshot_dependency_missing"), TEXT("a project package dependency is unavailable on disk"), Details);
        }
        auto Files = SnapshotPackageFiles(File, Project);
        if (Files.IsEmpty())
        {
            return MakeOperationError(Operation, RequestId, TEXT("snapshot_dependency_outside_project"), Name);
        }
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("package"), Name);
        Row->SetArrayField(TEXT("files"), Files);
        const UPackage* Loaded = FindPackage(nullptr, *Name);
        Row->SetBoolField(TEXT("unsaved_in_editor"), Loaded && Loaded->IsDirty());
        PackageRows.Add(MakeShared<FJsonValueObject>(Row));
        if (FPaths::GetExtension(File, true) == FPackageName::GetMapPackageExtension())
        {
            AddExternalPackages(Name, ExternalRoots, Seen, Packages);
        }
        TArray<FName> Dependencies;
        constexpr auto Category = UE::AssetRegistry::EDependencyCategory::Package;
        if (!Registry.GetDependencies(Package, Dependencies, Category))
        {
            Registry.ScanFilesSynchronous({FPaths::ConvertRelativePathToFull(File)});
            Registry.GetDependencies(Package, Dependencies, Category);
        }
        for (const FName Dependency : Dependencies)
        {
            if (!Seen.Contains(Dependency) && Transcode::IsProjectContentPackage(Dependency.ToString()))
            {
                Seen.Add(Dependency);
                Packages.Add(Dependency);
            }
        }
    }
    auto Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("project_file_path"), FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()));
    Data->SetStringField(TEXT("map_path"), Map);
    Data->SetArrayField(TEXT("packages"), PackageRows);
    Data->SetArrayField(TEXT("dirty_external_packages"), DirtyExternalPackages(ExternalRoots));
    auto Response = MakeEnvelope(Operation, RequestId, true);
    Response->SetObjectField(TEXT("data"), Data);
    return Response;
}
}

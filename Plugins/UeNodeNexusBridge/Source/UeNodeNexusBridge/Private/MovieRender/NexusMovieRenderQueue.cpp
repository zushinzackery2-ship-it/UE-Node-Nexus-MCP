#include "NexusMovieRender.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "MoviePipelineQueueSubsystem.h"
#include "ScopedTransaction.h"
#include "UeNodeNexusBridgeJson.h"
#include "UeNodeNexusBridgeTranscodeApi.h"
#include "UObject/Package.h"

namespace UeNodeNexusBridge::MovieRender
{
FObject Queue(const FString& Operation, const FString& RequestId, const FObject& Payload)
{
    auto* System = Subsystem();
    if (!System)
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_unavailable"), TEXT("Movie Render Queue editor subsystem is unavailable"));
    }
    bool bSettings = false;
    Payload->TryGetBoolField(TEXT("include_settings"), bSettings);
    if (Operation == TEXT("movie_render_queue_get"))
    {
        return Reply(Operation, RequestId, QueueJson(bSettings));
    }
    if (IsBusy())
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_busy"), TEXT("Queue edits require an idle editor and render executor"));
    }
    FString Path;
    Payload->TryGetStringField(TEXT("asset_path"), Path);
    if (!Path.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidObjectPath(Path))
    {
        return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("asset_path must be a /Game/Package.Asset object path"));
    }
    const FString PackageName = FPackageName::ObjectPathToPackageName(Path);
    UObject* Existing = StaticFindObject(UObject::StaticClass(), nullptr, *Path);
    if (!Existing && FPackageName::DoesPackageExist(PackageName))
    {
        Existing = LoadObject<UObject>(nullptr, *Path);
    }
    auto* Asset = Cast<UMoviePipelineQueue>(Existing);
    if (Existing && !Asset)
    {
        return MakeOperationError(Operation, RequestId, TEXT("asset_type_mismatch"), TEXT("Target asset is not a MoviePipelineQueue"));
    }
    bool bDryRun = false, bOverwrite = false;
    Payload->TryGetBoolField(TEXT("dry_run"), bDryRun);
    Payload->TryGetBoolField(TEXT("overwrite"), bOverwrite);
    auto Data = MakeShared<FJsonObject>();
    Data->SetBoolField(TEXT("dry_run"), bDryRun);
    Data->SetStringField(TEXT("asset_path"), Path);
    if (Operation == TEXT("movie_render_queue_load"))
    {
        if (!Asset)
        {
            return MakeOperationError(Operation, RequestId, TEXT("asset_not_found"), TEXT("Render queue asset was not found"));
        }
        if (!bDryRun)
        {
            const FScopedTransaction Transaction(NSLOCTEXT("Nexus", "LoadRenderQueue", "Load render queue"));
            System->GetQueue()->Modify();
            if (!System->LoadQueue(Asset, false))
            {
                return MakeOperationError(Operation, RequestId, TEXT("mrq_load_failed"), TEXT("UE could not load the render queue"));
            }
        }
    }
    else
    {
        if (Asset && !bOverwrite)
        {
            return MakeOperationError(Operation, RequestId, TEXT("asset_exists"), TEXT("Use overwrite=true to replace this queue asset"));
        }
        if (!bDryRun)
        {
            const FScopedTransaction Transaction(NSLOCTEXT("Nexus", "SaveRenderQueue", "Save render queue"));
            if (!Asset)
            {
                UPackage* Package = CreatePackage(*PackageName);
                Asset = NewObject<UMoviePipelineQueue>(Package, *FPackageName::ObjectPathToObjectName(Path), RF_Public | RF_Standalone | RF_Transactional);
                FAssetRegistryModule::AssetCreated(Asset);
            }
            Asset->Modify();
            Asset->CopyFrom(System->GetQueue());
            Asset->MarkPackageDirty();
            FString Error;
            if (!Transcode::SavePackageDirect(Asset, Error))
            {
                return MakeOperationError(Operation, RequestId, TEXT("mrq_save_failed"), Error);
            }
            System->GetQueue()->SetQueueOrigin(Asset);
            System->GetQueue()->SetIsDirty(false);
            Data->SetBoolField(TEXT("saved"), true);
        }
    }
    Data->SetObjectField(TEXT("queue"), QueueJson());
    return Reply(Operation, RequestId, Data);
}
}

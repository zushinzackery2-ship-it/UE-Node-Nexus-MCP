#include "NexusLandscapeHeight.h"
#include "UeNodeNexusBridgeOperations.h"

#include "Landscape.h"
#include "LandscapeComponent.h"
#include "HAL/PlatformTime.h"
#include "ScopedTransaction.h"
#include "Scene/NexusSceneApply.h"
#include "UeNodeNexusBridgeJson.h"
#include "UeNodeNexusBridgeObjectHelpers.h"

namespace UeNodeNexusBridge
{
namespace
{
using namespace LandscapeHeight;

bool IsRegionCurrent(const FRegion& Region)
{
    // The actor-wide test also includes readback work for other landscapes.
    return !Region.Components.ContainsByPredicate([](const ULandscapeComponent* Component)
    {
        constexpr uint32 HeightUpdates = ELandscapeLayerUpdateMode::Update_Heightmap_Types;
        return (Component->GetLayerUpdateFlagPerMode() & HeightUpdates) != 0
            || Component->GetPendingCollisionDataUpdate();
    });
}

TSharedRef<FJsonObject> HeightReport(const FRegion& Region, const TArray<uint16>& Samples)
{
    auto Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("actor_path"), Region.Landscape->GetPathName());
    Data->SetStringField(TEXT("edit_layer"), Region.LayerName);
    Data->SetStringField(TEXT("edit_layer_guid"), Region.Layer.IsValid() ? Region.Layer.ToString() : FString());
    Data->SetStringField(TEXT("height_reference"), Region.Layer.IsValid() ? TEXT("layer_contribution") : TEXT("world_z"));
    Data->SetObjectField(TEXT("region"), Describe(Region, Samples));
    Data->SetBoolField(TEXT("update_complete"), IsRegionCurrent(Region));
    TArray<TSharedPtr<FJsonValue>> Components;
    for (const auto* Component : Region.Components)
    {
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Component->GetName());
        Row->SetStringField(TEXT("component_path"), Component->GetPathName());
        const FIntPoint Base = Component->GetSectionBase();
        auto Section = MakeShared<FJsonObject>();
        Section->SetNumberField(TEXT("x"), Base.X);
        Section->SetNumberField(TEXT("y"), Base.Y);
        Row->SetObjectField(TEXT("section_base"), Section);
        auto Bounds = MakeShared<FJsonObject>();
        const FBox Box = Component->GetBounds().GetBox();
        Bounds->SetObjectField(TEXT("min"), MakeVectorJson(Box.Min));
        Bounds->SetObjectField(TEXT("max"), MakeVectorJson(Box.Max));
        Row->SetObjectField(TEXT("world_bounds"), Bounds);
        Components.Add(MakeShared<FJsonValueObject>(Row));
    }
    Data->SetArrayField(TEXT("affected_components"), Components);
    return Data;
}

TSharedPtr<FJsonObject> HeightResponse(const FString& Operation, const FString& RequestId,
    const TSharedRef<FJsonObject>& Data, const FString& ErrorCode = FString(), const FString& Error = FString())
{
    auto Response = MakeEnvelope(Operation, RequestId, ErrorCode.IsEmpty());
    Response->SetObjectField(TEXT("data"), Data);
    if (!ErrorCode.IsEmpty())
    {
        Response->SetObjectField(TEXT("error"), MakeError(ErrorCode, Error));
    }
    return Response;
}
}

TSharedPtr<FJsonObject> HandleLandscapeHeightRegionGet(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    FRegion Region;
    FString Error;
    TArray<uint16> Samples;
    if (!Resolve(*Payload, false, Region, Error) || !Read(Region, Region.Bounds, Samples, Error))
    {
        return MakeOperationError(Operation, RequestId, TEXT("landscape_region_unavailable"), Error);
    }
    if (!Region.Layer.IsValid() && !IsRegionCurrent(Region))
    {
        return MakeOperationError(Operation, RequestId, TEXT("landscape_update_pending"), TEXT("composite heightmap is still updating"));
    }
    const auto Data = HeightReport(Region, Samples);
    Data->SetStringField(TEXT("revision"), Revision(Region, Samples));
    if (!Encode(*Payload, Region, Samples, *Data, Error))
    {
        return MakeOperationError(Operation, RequestId, TEXT("landscape_sample_output_failed"), Error);
    }
    return HeightResponse(Operation, RequestId, Data);
}

TSharedPtr<FJsonObject> HandleLandscapeHeightRegionSet(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    const double StartedAt = FPlatformTime::Seconds();
    FRegion Region;
    FString Error;
    TArray<uint16> Before, Samples, Backup;
    if (!Resolve(*Payload, true, Region, Error) || !Read(Region, Region.Bounds, Before, Error))
    {
        return MakeOperationError(Operation, RequestId, TEXT("landscape_region_unavailable"), Error);
    }
    if (!Decode(*Payload, Region, Samples, Error))
    {
        return MakeOperationError(Operation, RequestId, TEXT("landscape_samples_invalid"), Error);
    }
    const FString BeforeRevision = Revision(Region, Before);
    FString Expected;
    if (Payload->TryGetStringField(TEXT("expected_revision"), Expected) && Expected != BeforeRevision)
    {
        auto Details = MakeShared<FJsonObject>();
        Details->SetStringField(TEXT("actual_revision"), BeforeRevision);
        return MakeOperationError(Operation, RequestId, TEXT("landscape_stale_revision"), TEXT("height region changed since read"), Details);
    }
    bool bDryRun = false, bSave = false;
    Payload->TryGetBoolField(TEXT("dry_run"), bDryRun);
    Payload->TryGetBoolField(TEXT("save"), bSave);
    auto Data = HeightReport(Region, Before);
    Data->SetBoolField(TEXT("dry_run"), bDryRun);
    Data->SetBoolField(TEXT("applied"), false);
    Data->SetBoolField(TEXT("saved"), false);
    Data->SetStringField(TEXT("before_revision"), BeforeRevision);
    Data->SetStringField(TEXT("after_revision"), BeforeRevision);
    Data->SetArrayField(TEXT("saved_packages"), {});
    if (bDryRun || Samples == Before)
    {
        return HeightResponse(Operation, RequestId, Data);
    }
    if (!Read(Region, Region.EditBounds, Backup, Error))
    {
        return MakeOperationError(Operation, RequestId, TEXT("landscape_region_unavailable"), Error);
    }
    auto Padded = Backup;
    const FIntPoint Offset = Region.Bounds.Min - Region.EditBounds.Min;
    const int32 Width = Region.Bounds.Width() + 1;
    for (int32 Y = 0; Y <= Region.Bounds.Height(); ++Y)
    {
        FMemory::Memcpy(Padded.GetData() + Offset.X + (Offset.Y + Y) * (Region.EditBounds.Width() + 1),
                        Samples.GetData() + Y * Width, Width * sizeof(uint16));
    }
    const double PreparedAt = FPlatformTime::Seconds();
    TArray<uint16> Observed;
    bool bExact = false, bRestored = false;
    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Nexus Landscape height region")));
        Region.Landscape->Modify();
        Write(Region, Padded);
        bExact = Read(Region, Region.EditBounds, Observed, Error) && Observed == Padded;
        if (!bExact)
        {
            Write(Region, Backup);
            bRestored = Read(Region, Region.EditBounds, Observed, Error) && Observed == Backup;
        }
    }
    const double WrittenAt = FPlatformTime::Seconds();
    for (auto* Component : Region.Components)
    {
        // SetHeightData queues the sculpt-in-progress mode. This operation also ends the edit.
        Component->RequestHeightmapUpdate(/*bUpdateAll=*/true, /*bUpdateCollision=*/true, /*bInUserTriggered=*/false);
    }
    // Resolve after closing the transaction so navigation and foliage can also update.
    Region.Landscape->ForceUpdateLayersContent();
    const double RefreshedAt = FPlatformTime::Seconds();
    if (!bExact)
    {
        UE_LOG(LogTemp, Error, TEXT("Nexus height region request=%s sample verification failed restored=%d"), *RequestId, bRestored);
        Data->SetBoolField(TEXT("restored"), bRestored);
        Data->SetBoolField(TEXT("update_complete"), IsRegionCurrent(Region));
        return HeightResponse(Operation, RequestId, Data, TEXT("landscape_update_failed"),
            bRestored ? TEXT("height verification failed and original samples were restored")
                      : TEXT("height verification and restoration failed"));
    }
    Data = HeightReport(Region, Samples);
    Data->SetBoolField(TEXT("dry_run"), false);
    Data->SetBoolField(TEXT("applied"), true);
    Data->SetBoolField(TEXT("changed"), true);
    Data->SetStringField(TEXT("before_revision"), BeforeRevision);
    Data->SetStringField(TEXT("after_revision"), Revision(Region, Samples));
    Scene::FApply Save;
    Save.World = Region.Landscape->GetWorld();
    Scene::FRows SavedRows, Saved, Failed;
    if (bSave && !Data->GetBoolField(TEXT("update_complete")))
    {
        Data->SetBoolField(TEXT("saved"), false);
        Data->SetArrayField(TEXT("saved_packages"), {});
        UE_LOG(LogTemp, Display, TEXT("Nexus height region request=%s samples applied; affected components are refreshing"), *RequestId);
        return HeightResponse(Operation, RequestId, Data, TEXT("landscape_update_pending"),
            TEXT("layer samples are applied; wait for the composite heightmap before saving"));
    }
    if (bSave)
    {
        for (const auto* Component : Region.Components)
        {
            Save.Touch(Component->GetLandscapeProxy());
        }
        Scene::SaveScene(Save, SavedRows, Failed);
        for (const auto& Row : SavedRows)
        {
            Saved.Add(MakeShared<FJsonValueString>(Scene::String(Row->AsObject(), TEXT("package"))));
        }
    }
    Data->SetBoolField(TEXT("saved"), bSave && Failed.IsEmpty());
    Data->SetArrayField(TEXT("saved_packages"), Saved);
    Data->SetArrayField(TEXT("failed_packages"), Failed);
    auto Timing = MakeShared<FJsonObject>();
    Timing->SetNumberField(TEXT("prepare"), (PreparedAt - StartedAt) * 1000.0);
    Timing->SetNumberField(TEXT("write_verify"), (WrittenAt - PreparedAt) * 1000.0);
    Timing->SetNumberField(TEXT("refresh"), (RefreshedAt - WrittenAt) * 1000.0);
    Timing->SetNumberField(TEXT("save"), bSave ? (FPlatformTime::Seconds() - RefreshedAt) * 1000.0 : 0.0);
    Data->SetObjectField(TEXT("timing_ms"), Timing);
    UE_LOG(LogTemp, Display, TEXT("Nexus height region request=%s vertices=%d components=%d saved=%d refresh_ms=%.3f"),
           *RequestId, Samples.Num(), Region.Components.Num(), bSave && Failed.IsEmpty(), (RefreshedAt - WrittenAt) * 1000.0);
    return Failed.IsEmpty() ? HeightResponse(Operation, RequestId, Data)
        : HeightResponse(Operation, RequestId, Data, TEXT("landscape_save_failed"), TEXT("inspect failed_packages"));
}
}

#include "UeNodeNexusNiagaraOps.h"

#include "UeNodeNexusBridgeAssetPaths.h"
#include "UeNodeNexusBridgeNiagaraHelpers.h"
#include "UeNodeNexusBridgeSaveResult.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "NiagaraSystem.h"
#include "UeNodeNexusBridgeJson.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include "NiagaraSystemFactoryNew.h"

namespace UeNodeNexusBridge
{
static bool IsCreateFormatSupported(const FString& Format)
{
    return Format.Equals(TEXT("summary"), ESearchCase::IgnoreCase)
        || Format.Equals(TEXT("full"), ESearchCase::IgnoreCase);
}

static TSharedPtr<FJsonObject> MakeInvalidCreateFormatResponse(const FString& Operation, const FString& RequestId, const FString& Format)
{
    TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, false);
    Response->SetObjectField(TEXT("error"), UeNodeNexusBridge::MakeError(TEXT("invalid_format"), FString::Printf(TEXT("Unsupported Niagara create format: %s"), *Format)));
    return Response;
}

static TSharedPtr<FJsonObject> MakeCreateFullResponseData(UNiagaraSystem* System, const FString& AssetPath, bool bDryRun, bool bSaved)
{
    TSharedPtr<FJsonObject> Data = MakeWriteData(
        bDryRun,
        !bDryRun && System != nullptr,
        !bDryRun && System != nullptr,
        MakeEmptyDiff(),
        MakePinIntegrity(true, {}, {}),
        MakeCompilePostCheck(false, false, true, 0, 0),
        MakeDirtyState(System));

    Data->SetStringField(TEXT("format"), TEXT("niagara_system_create_full"));
    Data->SetStringField(TEXT("asset_path"), System ? System->GetPathName() : AssetPath);
    Data->SetStringField(TEXT("asset_kind"), TEXT("niagara_system"));
    Data->SetStringField(TEXT("asset_class"), System ? System->GetClass()->GetPathName() : FString());
    Data->SetBoolField(TEXT("has_emitter_stack"), NiagaraSystemHasEmitterStack(System));
    Data->SetNumberField(TEXT("emitter_count"), System ? System->GetEmitterHandles().Num() : 0);
    Data->SetNumberField(TEXT("enabled_emitter_count"), CountEnabledNiagaraEmitters(System));
    Data->SetNumberField(TEXT("renderer_count"), CountNiagaraRenderers(System));
    Data->SetNumberField(TEXT("enabled_renderer_count"), CountEnabledNiagaraRenderers(System));
    const TSharedPtr<FJsonObject>* PostChecks = nullptr;
    if (Data->TryGetObjectField(TEXT("post_checks"), PostChecks) && PostChecks != nullptr)
    {
        const TSharedPtr<FJsonObject>* DirtyState = nullptr;
        if ((*PostChecks)->TryGetObjectField(TEXT("dirty_state"), DirtyState) && DirtyState != nullptr)
        {
            (*DirtyState)->SetBoolField(TEXT("saved"), bSaved);
        }
    }
    return Data;
}

static TSharedPtr<FJsonObject> MakeCreateSummaryResponseData(UNiagaraSystem* System, const FString& AssetPath, bool bDryRun, bool bSaved)
{
    TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("format"), TEXT("niagara_system_create_summary"));
    Data->SetBoolField(TEXT("dry_run"), bDryRun);
    Data->SetBoolField(TEXT("applied"), !bDryRun && System != nullptr);
    Data->SetBoolField(TEXT("changed"), !bDryRun && System != nullptr);
    Data->SetBoolField(TEXT("saved"), bSaved);
    Data->SetStringField(TEXT("asset_path"), System ? System->GetPathName() : AssetPath);
    Data->SetStringField(TEXT("asset_kind"), TEXT("niagara_system"));
    Data->SetBoolField(TEXT("has_emitter_stack"), NiagaraSystemHasEmitterStack(System));
    Data->SetNumberField(TEXT("emitter_count"), System ? System->GetEmitterHandles().Num() : 0);
    Data->SetNumberField(TEXT("enabled_emitter_count"), CountEnabledNiagaraEmitters(System));
    Data->SetNumberField(TEXT("renderer_count"), CountNiagaraRenderers(System));
    Data->SetNumberField(TEXT("enabled_renderer_count"), CountEnabledNiagaraRenderers(System));
    return Data;
}

static TSharedPtr<FJsonObject> MakeCreateResponseData(UNiagaraSystem* System, const FString& AssetPath, bool bDryRun, bool bSaved, const FString& Format)
{
    if (Format.Equals(TEXT("full"), ESearchCase::IgnoreCase))
    {
        return MakeCreateFullResponseData(System, AssetPath, bDryRun, bSaved);
    }
    return MakeCreateSummaryResponseData(System, AssetPath, bDryRun, bSaved);
}

static TSharedPtr<FJsonObject> CreateNiagaraSystemAsset(
    const FString& Operation,
    const FString& RequestId,
    const FString& AssetPath,
    const FString& SourceAssetPath,
    bool bCreateDefaultNodes,
    bool bDryRun,
    bool bSave,
    const FString& Format)
{
    FString PackageName;
    FString AssetName;
    FText Reason;
    if (!ParseAssetPath(AssetPath, PackageName, AssetName, Reason))
    {
        TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, false);
        Response->SetObjectField(TEXT("error"), UeNodeNexusBridge::MakeError(TEXT("invalid_asset_path"), Reason.ToString()));
        return Response;
    }

    const FString ObjectPath = PackageName + TEXT(".") + AssetName;
    FString PackageFilename;
    if (FindObject<UObject>(nullptr, *ObjectPath) != nullptr || FPackageName::DoesPackageExist(PackageName, &PackageFilename))
    {
        TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, false);
        Response->SetObjectField(TEXT("error"), UeNodeNexusBridge::MakeError(TEXT("asset_already_exists"), TEXT("Asset package already exists")));
        return Response;
    }

    UNiagaraSystem* SourceSystem = nullptr;
    if (!SourceAssetPath.IsEmpty())
    {
        SourceSystem = LoadObject<UNiagaraSystem>(nullptr, *SourceAssetPath);
        if (SourceSystem == nullptr)
        {
            TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, false);
            Response->SetObjectField(TEXT("error"), UeNodeNexusBridge::MakeError(TEXT("source_not_found"), TEXT("Source Niagara system could not be loaded")));
            return Response;
        }
    }

    if (bDryRun)
    {
        TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, true);
        Response->SetObjectField(TEXT("data"), MakeCreateResponseData(nullptr, ObjectPath, true, false, Format));
        return Response;
    }

    UPackage* Package = CreatePackage(*PackageName);
    UNiagaraSystem* System = SourceSystem != nullptr
        ? Cast<UNiagaraSystem>(StaticDuplicateObject(SourceSystem, Package, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional))
        : NewObject<UNiagaraSystem>(Package, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional);
    if (System == nullptr)
    {
        TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, false);
        Response->SetObjectField(TEXT("error"), UeNodeNexusBridge::MakeError(TEXT("asset_create_failed"), TEXT("Niagara system factory failed")));
        return Response;
    }

    if (SourceSystem == nullptr)
    {
        UNiagaraSystemFactoryNew::InitializeSystem(System, bCreateDefaultNodes);
    }
    // Finish Niagara post-load before authors add emitters. A first readiness
    // query would otherwise merge emitter scripts after their compilation.
    System->EnsureFullyLoaded();
    FAssetRegistryModule::AssetCreated(System);
    System->MarkPackageDirty();
    System->PostEditChange();

    const auto Save = SaveAssetWrite(System, bSave, false, true);
    TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, !Save.Failed());
    auto Data = MakeCreateResponseData(System, ObjectPath, false, Save.bSaved, Format);
    Response->SetObjectField(TEXT("data"), Data);
    TArray<TSharedPtr<FJsonValue>> Warnings;
    if (SourceSystem == nullptr)
    {
        AppendNiagaraEmptySystemWarning(System, Warnings);
    }
    if (Warnings.Num() > 0)
    {
        Response->SetArrayField(TEXT("warnings"), Warnings);
    }
    ApplyAssetWriteSave(Response, Data, Save);
    return Response;
}

TSharedPtr<FJsonObject> HandleNiagaraSystemCreate(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    FString AssetPath;
    if (!Payload->TryGetStringField(TEXT("asset_path"), AssetPath) || AssetPath.IsEmpty())
    {
        TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, false);
        Response->SetObjectField(TEXT("error"), UeNodeNexusBridge::MakeError(TEXT("invalid_request"), TEXT("asset_path is required")));
        return Response;
    }

    FString TemplateAssetPath;
    FString SourceAssetPath;
    bool bCreateDefaultNodes = true;
    bool bDryRun = true;
    bool bSave = false;
    FString Format = TEXT("summary");
    Payload->TryGetStringField(TEXT("template_asset_path"), TemplateAssetPath);
    Payload->TryGetStringField(TEXT("source_asset_path"), SourceAssetPath);
    if (SourceAssetPath.IsEmpty())
    {
        SourceAssetPath = TemplateAssetPath;
    }
    Payload->TryGetBoolField(TEXT("create_default_nodes"), bCreateDefaultNodes);
    Payload->TryGetBoolField(TEXT("dry_run"), bDryRun);
    Payload->TryGetBoolField(TEXT("save"), bSave);
    Payload->TryGetStringField(TEXT("format"), Format);
    if (!IsCreateFormatSupported(Format))
    {
        return MakeInvalidCreateFormatResponse(Operation, RequestId, Format);
    }
    return CreateNiagaraSystemAsset(Operation, RequestId, AssetPath, SourceAssetPath, bCreateDefaultNodes, bDryRun, bSave, Format);
}

TSharedPtr<FJsonObject> HandleNiagaraSystemDuplicate(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    FString SourceAssetPath;
    FString DestinationAssetPath;
    if (!Payload->TryGetStringField(TEXT("source_asset_path"), SourceAssetPath) || !Payload->TryGetStringField(TEXT("destination_asset_path"), DestinationAssetPath))
    {
        TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, false);
        Response->SetObjectField(TEXT("error"), UeNodeNexusBridge::MakeError(TEXT("invalid_request"), TEXT("source_asset_path and destination_asset_path are required")));
        return Response;
    }

    bool bDryRun = true;
    bool bSave = false;
    FString Format = TEXT("summary");
    Payload->TryGetBoolField(TEXT("dry_run"), bDryRun);
    Payload->TryGetBoolField(TEXT("save"), bSave);
    Payload->TryGetStringField(TEXT("format"), Format);
    if (!IsCreateFormatSupported(Format))
    {
        return MakeInvalidCreateFormatResponse(Operation, RequestId, Format);
    }
    return CreateNiagaraSystemAsset(Operation, RequestId, DestinationAssetPath, SourceAssetPath, true, bDryRun, bSave, Format);
}

}

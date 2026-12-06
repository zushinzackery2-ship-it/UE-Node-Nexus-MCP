#include "UeNodeNexusBridgeOperations.h"

#include "HAL/PlatformTime.h"
#include "UeNodeNexusBridgeJson.h"

namespace UeNodeNexusBridge
{
TSharedPtr<FJsonObject> HandleBridgeBatchExecute(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    static const TSet<FString> Allowed
    {
        TEXT("level_current_get"), TEXT("level_actor_get"), TEXT("level_actor_transform_get"), TEXT("viewport_camera_get"),
        TEXT("component_materials_get"), TEXT("object_properties_get"), TEXT("asset_get"),
        TEXT("viewport_camera_set"), TEXT("level_actor_transform_set"), TEXT("component_materials_set")
    };
    const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
    if (!Payload->TryGetArrayField(TEXT("operations"), Items) || Items->IsEmpty() || Items->Num() > 100)
    {
        return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("expected 1 to 100 short bridge operations"));
    }
    TArray<TPair<FString, TSharedPtr<FJsonObject>>> Calls;
    for (const auto& Value : *Items)
    {
        const TSharedPtr<FJsonObject>* Item = nullptr;
        const TSharedPtr<FJsonObject>* Arguments = nullptr;
        FString Name;
        if (!Value || !Value->TryGetObject(Item) || !(*Item)->TryGetStringField(TEXT("operation"), Name)
            || !Allowed.Contains(Name) || !(*Item)->TryGetObjectField(TEXT("payload"), Arguments))
        {
            return MakeOperationError(Operation, RequestId, TEXT("invalid_bridge_batch"), TEXT("only registered lightweight bridge operations can be grouped"));
        }
        Calls.Emplace(MoveTemp(Name), *Arguments);
    }
    bool bContinue = false;
    Payload->TryGetBoolField(TEXT("continue_on_error"), bContinue);
    TArray<TSharedPtr<FJsonValue>> Results;
    const double Deadline = FPlatformTime::Seconds() + 0.008;
    for (const auto& Call : Calls)
    {
        const auto Result = DispatchOperation(Call.Key, RequestId, Call.Value);
        Results.Add(MakeShared<FJsonValueObject>(Result));
        if ((!bContinue && !Result->GetBoolField(TEXT("ok"))) || FPlatformTime::Seconds() >= Deadline)
        {
            break;
        }
    }
    auto Data = MakeShared<FJsonObject>();
    Data->SetArrayField(TEXT("items"), Results);
    auto Response = MakeEnvelope(Operation, RequestId, true);
    Response->SetObjectField(TEXT("data"), Data);
    return Response;
}
}

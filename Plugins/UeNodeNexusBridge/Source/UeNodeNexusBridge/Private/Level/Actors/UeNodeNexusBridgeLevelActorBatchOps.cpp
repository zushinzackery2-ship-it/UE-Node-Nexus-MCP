#include "UeNodeNexusBridgeOperations.h"

#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ScopedTransaction.h"
#include "Scene/NexusSceneApply.h"
#include "UeNodeNexusBridgeJson.h"

namespace UeNodeNexusBridge
{
namespace
{
using FActorOperation = TSharedPtr<FJsonObject>(*)(const FString&, const FString&, const TSharedPtr<FJsonObject>&);

AActor* FindBatchActor(UWorld* World, const FString& Path)
{
    AActor* Actor = Path.IsEmpty() ? nullptr : FindObject<AActor>(nullptr, *Path);
    return IsValid(Actor) && Actor->GetWorld() == World ? Actor : nullptr;
}

TSharedPtr<FJsonObject> InvokeBatchActor(UWorld* World, FActorOperation Handler, const FString& Operation,
    const FString& RequestId, const TSharedPtr<FJsonObject>& Item)
{
    if (Handler != HandleLevelActorSpawn && !FindBatchActor(World, Scene::String(Item, TEXT("actor_path"))))
    {
        return MakeOperationError(Operation, RequestId, TEXT("actor_not_found"), TEXT("actor must belong to the loaded editor world"));
    }
    return Handler(Operation, RequestId, Item);
}

TSharedPtr<FJsonObject> RunActorBatch(const FString& Operation, const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload, FActorOperation Handler)
{
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!World || World->WorldType != EWorldType::Editor || !World->GetCurrentLevel())
    {
        return MakeOperationError(Operation, RequestId, TEXT("editor_world_unavailable"), TEXT("an editable level is required"));
    }
    const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
    if (!Payload->TryGetArrayField(TEXT("items"), Values) || Values->IsEmpty() || Values->Num() > 100)
    {
        return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("items must contain 1 to 100 actor operations"));
    }
    bool bDryRun = false;
    bool bSave = false;
    Payload->TryGetBoolField(TEXT("dry_run"), bDryRun);
    Payload->TryGetBoolField(TEXT("save"), bSave);
    Scene::FRows Preview;
    TArray<TSharedPtr<FJsonObject>> Items;
    for (int32 Index = 0; Index < Values->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>* Value = nullptr;
        if (!(*Values)[Index] || !(*Values)[Index]->TryGetObject(Value) || !Value->IsValid())
        {
            return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("every item must be an object"));
        }
        auto Item = MakeShared<FJsonObject>(**Value);
        Item->SetBoolField(TEXT("dry_run"), true);
        const auto Response = InvokeBatchActor(World, Handler, Operation, RequestId, Item);
        if (!Response->GetBoolField(TEXT("ok")))
        {
            auto Details = MakeShared<FJsonObject>();
            Details->SetNumberField(TEXT("index"), Index);
            Details->SetObjectField(TEXT("item_error"), Response->GetObjectField(TEXT("error")));
            return MakeOperationError(Operation, RequestId, TEXT("actor_batch_preflight_failed"), TEXT("an actor operation failed preflight"), Details);
        }
        Preview.Add(MakeShared<FJsonValueObject>(Response->GetObjectField(TEXT("data"))));
        Items.Add(Item);
    }

    auto Data = MakeShared<FJsonObject>();
    const FString Map = World->GetOutermost()->GetName();
    Data->SetStringField(TEXT("map_path"), Map);
    Data->SetBoolField(TEXT("dry_run"), bDryRun);
    Data->SetNumberField(TEXT("total"), Items.Num());
    Data->SetBoolField(TEXT("package_dirty"), World->GetOutermost()->IsDirty());
    Data->SetBoolField(TEXT("applied"), false);
    Data->SetBoolField(TEXT("saved"), false);
    if (bDryRun)
    {
        auto Response = MakeEnvelope(Operation, RequestId, true);
        Data->SetArrayField(TEXT("items"), Preview);
        Response->SetObjectField(TEXT("data"), Data);
        return Response;
    }

    Scene::FApply SaveContext;
    SaveContext.World = World;
    Scene::FRows Results, SavedRows, FailedPackages, ActorPaths;
    TSharedPtr<FJsonObject> Error;
    bool bChanged = false;
    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Nexus actor batch")));
        for (int32 Index = 0; Index < Items.Num(); ++Index)
        {
            const auto& Item = Items[Index];
            Item->SetBoolField(TEXT("dry_run"), false);
            const auto Response = InvokeBatchActor(World, Handler, Operation, RequestId, Item);
            const TSharedPtr<FJsonObject>* ActorData = nullptr;
            if (Response->TryGetObjectField(TEXT("data"), ActorData) && ActorData->IsValid())
            {
                FString Path = Scene::String(*ActorData, TEXT("actor_path"));
                if (!Path.IsEmpty())
                {
                    ActorPaths.Add(MakeShared<FJsonValueString>(Path));
                }
                Results.Add(MakeShared<FJsonValueObject>(MakeShared<FJsonObject>(**ActorData)));
            }
            bool bItemChanged = false;
            if (ActorData && ActorData->IsValid() && (*ActorData)->TryGetBoolField(TEXT("changed"), bItemChanged) && bItemChanged)
            {
                bChanged = true;
                if (AActor* Actor = FindBatchActor(World, Scene::String(*ActorData, TEXT("actor_path"))))
                {
                    SaveContext.Touch(Actor);
                }
            }
            if (!Response->GetBoolField(TEXT("ok")))
            {
                Error = Response->GetObjectField(TEXT("error"));
                Data->SetNumberField(TEXT("failed_step_index"), Index);
                break;
            }
        }
    }
    bool bSaved = false;
    if (!Error && bSave)
    {
        bSaved = Scene::SaveScene(SaveContext, SavedRows, FailedPackages);
        if (!bSaved)
        {
            Error = MakeError(TEXT("actor_batch_save_failed"), TEXT("inspect failed_packages for paths that could not be saved"));
        }
    }
    Scene::FRows SavedPackages, SavedMaps;
    for (const auto& Row : SavedRows)
    {
        const FString Name = Scene::String(Row->AsObject(), TEXT("package"));
        SavedPackages.Add(MakeShared<FJsonValueString>(Name));
        if (Name == Map)
        {
            SavedMaps.Add(MakeShared<FJsonValueString>(Name));
        }
    }
    Data->SetBoolField(TEXT("applied"), bChanged);
    Data->SetBoolField(TEXT("changed"), bChanged);
    Data->SetBoolField(TEXT("saved"), bSaved);
    Data->SetBoolField(TEXT("package_dirty"), World->GetOutermost()->IsDirty());
    Data->SetArrayField(TEXT("items"), Results);
    Data->SetArrayField(TEXT("actor_paths"), ActorPaths);
    if (Handler == HandleLevelActorSpawn)
    {
        Data->SetArrayField(TEXT("created_ids"), ActorPaths);
    }
    Data->SetArrayField(TEXT("saved_packages"), SavedPackages);
    Data->SetArrayField(TEXT("saved_maps"), SavedMaps);
    Data->SetArrayField(TEXT("failed_packages"), FailedPackages);
    auto Response = MakeEnvelope(Operation, RequestId, !Error);
    Response->SetObjectField(TEXT("data"), Data);
    if (Error)
    {
        Response->SetObjectField(TEXT("error"), Error);
    }
    return Response;
}
}

TSharedPtr<FJsonObject> HandleLevelActorsSpawnBatch(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    return RunActorBatch(Operation, RequestId, Payload, HandleLevelActorSpawn);
}

TSharedPtr<FJsonObject> HandleLevelActorsTransformSet(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    return RunActorBatch(Operation, RequestId, Payload, HandleLevelActorTransformSet);
}

TSharedPtr<FJsonObject> HandleLevelActorsPropertiesSet(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    return RunActorBatch(Operation, RequestId, Payload, HandleLevelActorPropertiesSet);
}
}

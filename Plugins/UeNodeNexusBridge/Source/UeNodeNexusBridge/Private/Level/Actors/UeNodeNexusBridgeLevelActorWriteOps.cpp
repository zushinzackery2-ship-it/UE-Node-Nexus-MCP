#include "UeNodeNexusBridgeOperations.h"
#include "UeNodeNexusBridgeLevelActorWriteInternal.h"

#include "Editor.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "Subsystems/EditorActorSubsystem.h"
#include "UeNodeNexusBridgeJson.h"
#include "UeNodeNexusBridgeObjectHelpers.h"

namespace UeNodeNexusBridge
{
bool ReadVectorField(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, FVector& OutValue)
{
    const TSharedPtr<FJsonObject>* Object = nullptr;
    if (!Payload->TryGetObjectField(Field, Object) || Object == nullptr || !Object->IsValid())
    {
        return false;
    }
    double X = 0.0, Y = 0.0, Z = 0.0;
    (*Object)->TryGetNumberField(TEXT("x"), X);
    (*Object)->TryGetNumberField(TEXT("y"), Y);
    (*Object)->TryGetNumberField(TEXT("z"), Z);
    OutValue = FVector(X, Y, Z);
    return true;
}

bool ReadRotatorField(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, FRotator& OutValue)
{
    const TSharedPtr<FJsonObject>* Object = nullptr;
    if (!Payload->TryGetObjectField(Field, Object) || Object == nullptr || !Object->IsValid())
    {
        return false;
    }
    double Pitch = 0.0, Yaw = 0.0, Roll = 0.0;
    (*Object)->TryGetNumberField(TEXT("pitch"), Pitch);
    (*Object)->TryGetNumberField(TEXT("yaw"), Yaw);
    (*Object)->TryGetNumberField(TEXT("roll"), Roll);
    OutValue = FRotator(Pitch, Yaw, Roll);
    return true;
}

UEditorActorSubsystem* GetActorSubsystemOrError(const FString& Operation, const FString& RequestId, TSharedPtr<FJsonObject>& OutError)
{
    UEditorActorSubsystem* ActorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UEditorActorSubsystem>() : nullptr;
    if (ActorSubsystem == nullptr)
    {
        OutError = MakeOperationError(Operation, RequestId, TEXT("editor_actor_subsystem_unavailable"), TEXT("UEditorActorSubsystem is not available"));
    }
    return ActorSubsystem;
}

AActor* ResolveActorOrError(const TSharedPtr<FJsonObject>& Payload, const FString& Operation, const FString& RequestId, TSharedPtr<FJsonObject>& OutError)
{
    FString ActorPath;
    if (!Payload->TryGetStringField(TEXT("actor_path"), ActorPath) || ActorPath.IsEmpty())
    {
        OutError = MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("actor_path is required"));
        return nullptr;
    }
    AActor* Actor = Cast<AActor>(ResolveObjectByPath(ActorPath));
    if (Actor == nullptr)
    {
        OutError = MakeOperationError(Operation, RequestId, TEXT("actor_not_found"), TEXT("Actor could not be resolved"));
    }
    return Actor;
}

TSharedPtr<FJsonObject> MakeActorWriteData(AActor* Actor, bool bDryRun, bool bApplied)
{
    TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
    if (Actor != nullptr)
    {
        Data->SetStringField(TEXT("actor_path"), Actor->GetPathName());
        Data->SetStringField(TEXT("actor_label"), Actor->GetActorLabel());
        Data->SetStringField(TEXT("class_path"), Actor->GetClass() ? Actor->GetClass()->GetPathName() : FString());
    }
    Data->SetBoolField(TEXT("dry_run"), bDryRun);
    Data->SetBoolField(TEXT("applied"), bApplied);
    Data->SetBoolField(TEXT("changed"), bApplied);
    return Data;
}

TSharedPtr<FJsonObject> HandleLevelActorDelete(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    TSharedPtr<FJsonObject> Error;
    UEditorActorSubsystem* ActorSubsystem = GetActorSubsystemOrError(Operation, RequestId, Error);
    if (ActorSubsystem == nullptr)
    {
        return Error;
    }
    AActor* Actor = ResolveActorOrError(Payload, Operation, RequestId, Error);
    if (Actor == nullptr)
    {
        return Error;
    }

    bool bDryRun = true;
    Payload->TryGetBoolField(TEXT("dry_run"), bDryRun);

    TSharedPtr<FJsonObject> Data = MakeActorWriteData(Actor, bDryRun, false);
    if (!bDryRun)
    {
        if (!ActorSubsystem->DestroyActor(Actor))
        {
            return MakeOperationError(Operation, RequestId, TEXT("delete_failed"), TEXT("Editor refused to destroy the actor"));
        }
        Data->SetBoolField(TEXT("applied"), true);
        Data->SetBoolField(TEXT("changed"), true);
    }

    TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, true);
    Response->SetObjectField(TEXT("data"), Data);
    return Response;
}

TSharedPtr<FJsonObject> HandleLevelActorTransformSet(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    TSharedPtr<FJsonObject> Error;
    AActor* Actor = ResolveActorOrError(Payload, Operation, RequestId, Error);
    if (Actor == nullptr)
    {
        return Error;
    }

    FVector Location;
    const bool bHasLocation = ReadVectorField(Payload, TEXT("location"), Location);
    FRotator Rotation;
    const bool bHasRotation = ReadRotatorField(Payload, TEXT("rotation"), Rotation);
    FVector Scale;
    const bool bHasScale = ReadVectorField(Payload, TEXT("scale"), Scale);
    if (!bHasLocation && !bHasRotation && !bHasScale)
    {
        return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("provide at least one of location / rotation / scale"));
    }
    FString Space = TEXT("world");
    Payload->TryGetStringField(TEXT("space"), Space);
    const bool bRelative = Space == TEXT("relative");
    USceneComponent* Root = Actor->GetRootComponent();
    if (Space != TEXT("world") && !bRelative)
    {
        return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("space must be world or relative"));
    }
    if (!Root)
    {
        return MakeOperationError(Operation, RequestId, TEXT("root_component_missing"), TEXT("a root component is required to change the transform"));
    }

    bool bDryRun = false;
    Payload->TryGetBoolField(TEXT("dry_run"), bDryRun);

    TSharedPtr<FJsonObject> Data = MakeActorWriteData(Actor, bDryRun, !bDryRun);
    Data->SetObjectField(TEXT("transform_before"), MakeTransformJson(Actor->GetActorTransform()));
    if (!bDryRun)
    {
        Actor->Modify();
        Root->Modify();
        if (bRelative)
        {
            FTransform Transform = Root->GetRelativeTransform();
            if (bHasLocation) Transform.SetLocation(Location);
            if (bHasRotation) Transform.SetRotation(Rotation.Quaternion());
            if (bHasScale) Transform.SetScale3D(Scale);
            Root->SetRelativeTransform(Transform);
        }
        if (!bRelative && bHasLocation)
        {
            Actor->SetActorLocation(Location);
        }
        if (!bRelative && bHasRotation)
        {
            Actor->SetActorRotation(Rotation);
        }
        if (!bRelative && bHasScale)
        {
            Actor->SetActorScale3D(Scale);
        }
        Actor->MarkPackageDirty();
    }
    Data->SetObjectField(TEXT("transform_after"), MakeTransformJson(Actor->GetActorTransform()));

    TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, true);
    Response->SetObjectField(TEXT("data"), Data);
    return Response;
}
}

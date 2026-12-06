#include "UeNodeNexusBridgeLevelActorWriteInternal.h"
#include "UeNodeNexusBridgeOperations.h"

#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Subsystems/EditorActorSubsystem.h"
#include "UeNodeNexusBridgeJson.h"
#include "UeNodeNexusBridgeObjectHelpers.h"

namespace UeNodeNexusBridge
{
namespace
{
UClass* ResolveActorClass(const FString& ClassPath)
{
    if (UClass* Direct = LoadClass<AActor>(nullptr, *ClassPath))
    {
        return Direct;
    }
    if (!ClassPath.Contains(TEXT("/")))
    {
        if (UClass* EngineClass = LoadClass<AActor>(nullptr, *FString::Printf(TEXT("/Script/Engine.%s"), *ClassPath)))
        {
            return EngineClass;
        }
    }
    if (UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *ClassPath))
    {
        UClass* Generated = Blueprint->GeneratedClass;
        if (Generated != nullptr && Generated->IsChildOf(AActor::StaticClass()))
        {
            return Generated;
        }
    }
    return nullptr;
}
}

TSharedPtr<FJsonObject> HandleLevelActorSpawn(const FString& Operation, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    TSharedPtr<FJsonObject> Error;
    UEditorActorSubsystem* ActorSubsystem = GetActorSubsystemOrError(Operation, RequestId, Error);
    if (ActorSubsystem == nullptr)
    {
        return Error;
    }

    FString ClassPath;
    if (!Payload->TryGetStringField(TEXT("class_path"), ClassPath) || ClassPath.IsEmpty())
    {
        return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("class_path is required"));
    }
    UClass* ActorClass = ResolveActorClass(ClassPath);
    if (ActorClass == nullptr || ActorClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
    {
        return MakeOperationError(Operation, RequestId, TEXT("class_not_found"), TEXT("class_path did not resolve to an AActor subclass"));
    }

    FVector Location = FVector::ZeroVector;
    ReadVectorField(Payload, TEXT("location"), Location);
    FRotator Rotation = FRotator::ZeroRotator;
    ReadRotatorField(Payload, TEXT("rotation"), Rotation);
    FVector Scale = FVector::OneVector;
    const bool bHasScale = ReadVectorField(Payload, TEXT("scale"), Scale);
    FString Label;
    Payload->TryGetStringField(TEXT("label"), Label);
    FString Folder;
    const bool bSetFolder = Payload->TryGetStringField(TEXT("folder"), Folder);
    TArray<FName> Tags;
    const TArray<TSharedPtr<FJsonValue>>* TagValues = nullptr;
    const bool bSetTags = Payload->TryGetArrayField(TEXT("tags"), TagValues);
    if (bSetTags)
    {
        for (const auto& Value : *TagValues)
        {
            FString Tag;
            if (!Value || !Value->TryGetString(Tag) || Tag.IsEmpty())
            {
                return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("tags must contain non-empty strings"));
            }
            Tags.AddUnique(FName(*Tag));
        }
    }

    bool bDryRun = false;
    Payload->TryGetBoolField(TEXT("dry_run"), bDryRun);

    if (bDryRun)
    {
        TSharedPtr<FJsonObject> Data = MakeActorWriteData(nullptr, true, false);
        Data->SetStringField(TEXT("class_path"), ActorClass->GetPathName());
        Data->SetObjectField(TEXT("location"), MakeVectorJson(Location));
        Data->SetObjectField(TEXT("rotation"), MakeRotatorJson(Rotation));
        TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, true);
        Response->SetObjectField(TEXT("data"), Data);
        return Response;
    }

    UWorld* World = GEditor->GetEditorWorldContext().World();
    ULevel* Level = World != nullptr ? World->GetCurrentLevel() : nullptr;
    if (Level == nullptr || World->WorldType != EWorldType::Editor)
    {
        return MakeOperationError(Operation, RequestId, TEXT("editor_world_unavailable"), TEXT("An editable level is required to spawn an actor"));
    }

    FActorSpawnParameters SpawnParameters;
    SpawnParameters.OverrideLevel = Level;
    SpawnParameters.ObjectFlags = RF_Transactional;
    SpawnParameters.bCreateActorPackage = Level->IsUsingExternalActors();
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Level->Modify();
    AActor* Actor = World->SpawnActor<AActor>(ActorClass, FTransform(Rotation, Location), SpawnParameters);
    if (Actor == nullptr)
    {
        return MakeOperationError(Operation, RequestId, TEXT("spawn_failed"), TEXT("Editor refused to spawn the actor"));
    }
    if (bHasScale)
    {
        Actor->SetActorScale3D(Scale);
    }
    if (!Label.IsEmpty())
    {
        Actor->SetActorLabel(Label);
    }
    if (bSetFolder)
    {
        Actor->SetFolderPath(FName(*Folder));
    }
    if (bSetTags)
    {
        Actor->Tags = MoveTemp(Tags);
    }
    Actor->MarkPackageDirty();

    TSharedPtr<FJsonObject> Data = MakeActorWriteData(Actor, false, true);
    Data->SetObjectField(TEXT("transform"), MakeTransformJson(Actor->GetActorTransform()));
    TSharedPtr<FJsonObject> Response = MakeEnvelope(Operation, RequestId, true);
    Response->SetObjectField(TEXT("data"), Data);
    return Response;
}
}

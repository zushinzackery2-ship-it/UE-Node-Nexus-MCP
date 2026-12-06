#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class AActor;
class UEditorActorSubsystem;

namespace UeNodeNexusBridge
{
bool ReadVectorField(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, FVector& OutValue);
bool ReadRotatorField(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, FRotator& OutValue);
UEditorActorSubsystem* GetActorSubsystemOrError(const FString& Operation, const FString& RequestId, TSharedPtr<FJsonObject>& OutError);
TSharedPtr<FJsonObject> MakeActorWriteData(AActor* Actor, bool bDryRun, bool bApplied);
}

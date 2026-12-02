#pragma once

#include "CoreMinimal.h"

class UBlueprint;

namespace UeNodeNexusBridge::Transcode
{
struct FApplyContext;

bool StageBlueprintDefault(UBlueprint* Blueprint, const FString& Name, const FString& Value, FString& Error, bool bCompile = true);
FString BlueprintDefaultText(UBlueprint* Blueprint, const FName Name);
void FinishBlueprintDefaults(UBlueprint* Blueprint, FApplyContext& Context);
}

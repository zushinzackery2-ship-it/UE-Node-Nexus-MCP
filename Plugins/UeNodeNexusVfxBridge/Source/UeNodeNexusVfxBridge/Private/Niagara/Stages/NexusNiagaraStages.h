#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "NiagaraCommon.h"

class UNiagaraNodeOutput;
class UNiagaraSystem;
struct FNiagaraEmitterHandle;
class FProperty;
class UNiagaraSimulationStageBase;

namespace UeNodeNexusBridge::Transcode
{
struct FApplyContext;
}

namespace UeNodeNexusBridge::VfxTranscode
{
struct FInputBindingContext;
TArray<TSharedPtr<FJsonValue>> ExportNiagaraStages(FNiagaraEmitterHandle& Handle);
FString NiagaraStackGroup(UNiagaraNodeOutput& Output);
bool ResolveNiagaraStackGroup(const FString& Group, const TMap<FString, FString>& Ids,
    ENiagaraScriptUsage& Usage, FGuid& UsageId);
bool ApplyNiagaraStage(UNiagaraSystem& System, FNiagaraEmitterHandle& Handle,
    const TSharedPtr<FJsonObject>& Op, Transcode::FApplyContext& Context,
    FInputBindingContext& Bindings, FString& Error);
bool StageBindingText(FProperty& Property, UNiagaraSimulationStageBase& Stage, FString& Text);
bool SetStageBinding(FProperty& Property, UNiagaraSimulationStageBase& Stage, FNiagaraEmitterHandle& Handle,
    const FString& Value, FString& Error);
}

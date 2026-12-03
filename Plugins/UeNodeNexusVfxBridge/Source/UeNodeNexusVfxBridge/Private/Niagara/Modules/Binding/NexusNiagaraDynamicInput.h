#pragma once
#include "NexusNiagaraInputBinding.h"

namespace UeNodeNexusBridge::VfxTranscode
{
bool ApplyDynamicInput(UNiagaraSystem& System, FNiagaraEmitterHandle& Emitter,
    UNiagaraNodeFunctionCall& Module, const FString& Name, const TSharedPtr<FJsonObject>& Tree,
    FInputBindingContext& Context, bool& Changed, FInputBindingError& Error);
}

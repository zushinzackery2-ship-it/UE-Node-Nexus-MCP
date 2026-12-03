#include "NexusNiagaraDynamicInput.h"
#include "NexusNiagaraInputMetadata.h"
#include "EdGraphSchema_Niagara.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSystem.h"
#include "UeNodeNexusBridgeNiagaraModuleStack.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"

namespace UeNodeNexusBridge::VfxTranscode
{
namespace
{
bool MatchesType(UNiagaraScript* Script, const FNiagaraTypeDefinition& Type)
{
    auto* Source = Script ? Cast<UNiagaraScriptSource>(Script->GetLatestSource()) : nullptr;
    if (!Script || !Script->IsAsset() || Script->Usage != ENiagaraScriptUsage::DynamicInput || !Source || !Source->NodeGraph)
    {
        return false;
    }
    TArray<UNiagaraNodeOutput*> Outputs;
    Source->NodeGraph->GetNodesOfClass(Outputs);
    if (Outputs.Num() != 1)
    {
        return false;
    }
    FPinCollectorArray Pins;
    Outputs[0]->GetInputPins(Pins);
    return Pins.Num() == 1 && FNiagaraEditorUtilities::AreTypesAssignable(
        GetDefault<UEdGraphSchema_Niagara>()->PinToTypeDefinition(Pins[0]), Type);
}
}

bool ApplyDynamicInput(UNiagaraSystem& System, FNiagaraEmitterHandle& Emitter,
    UNiagaraNodeFunctionCall& Module, const FString& Name, const TSharedPtr<FJsonObject>& Tree,
    FInputBindingContext& Context, bool& Changed, FInputBindingError& Error)
{
    FNiagaraVariable Variable;
    if (!ResolveModuleInput(Module, Name, Variable, Error))
    {
        return false;
    }
    auto* Input = Context.Resolve(System, Emitter, Module, Variable, Error);
    auto* Script = LoadObject<UNiagaraScript>(nullptr, *Tree->GetStringField(TEXT("script")));
    const auto* Metadata = Module.GetCalledGraph()->GetScriptVariable(Variable.GetName());
    if (!Input || !MatchesType(Script, Variable.GetType()) || (Metadata && Metadata->GetIsStaticSwitch()))
    {
        Error = {TEXT("dynamic_input_type_mismatch"), TEXT("dynamic script output must match a runtime input type")};
        return false;
    }
    auto* Dynamic = Input->GetDynamicInputNode();
    if (!Dynamic || Dynamic->FunctionScript != Script)
    {
        Input->SetDynamicInput(Script);
        Changed = true;
    }
    Input = Context.Resolve(System, Emitter, Module, Variable, Error);
    Dynamic = Input ? Input->GetDynamicInputNode() : nullptr;
    if (!Dynamic || Dynamic->FunctionScript != Script)
    {
        Error = {TEXT("dynamic_input_readback_mismatch"), TEXT("native stack did not create the requested dynamic function")};
        return false;
    }
    const auto Values = Tree->GetObjectField(TEXT("inputs"));
    TArray<FString> Resets;
    for (auto* Child : Input->GetChildInputs())
    {
        if (&Child->GetInputFunctionCallNode() != Dynamic || !Child->CanReset())
        {
            continue;
        }
        FString ChildName = Child->GetInputParameterHandle().GetParameterHandleString().ToString();
        ChildName.RemoveFromStart(TEXT("Module."));
        if (!Values->HasField(ChildName))
        {
            Resets.Add(ChildName);
        }
    }
    // Inline condition toggles are omitted from Niagara's stack child list.
    // Their native function pins still own overrides and must reset as well.
    for (const auto& Pair : Dynamic->GetCalledGraph()->GetAllMetaData())
    {
        if (!Pair.Value || !Pair.Value->GetIsStaticSwitch() || !Pair.Value->Metadata.bInlineEditConditionToggle
            || !FindModuleOverridePin(*Dynamic, Pair.Key.GetName()))
        {
            continue;
        }
        FString ChildName = Pair.Key.GetName().ToString();
        ChildName.RemoveFromStart(TEXT("Module."));
        if (!Values->HasField(ChildName))
        {
            Resets.AddUnique(ChildName);
        }
    }
    for (const auto& Reset : Resets)
    {
        bool ChildChanged = false;
        if (!ApplyNativeInput(System, Emitter, *Dynamic, Reset, TEXT(""), TEXT("ns_module_input_reset"),
            false, Context, ChildChanged, Error))
        {
            return false;
        }
        Changed |= ChildChanged;
    }
    TArray<FString> Names;
    for (const auto& Pair : Values->Values)
    {
        Names.Add(FString(Pair.Key));
    }
    // Static switches determine which runtime child inputs exist in the native stack.
    Names.StableSort([Dynamic](const auto& A, const auto& B)
    {
        const auto IsStatic = [Dynamic](const FString& Key)
        {
            FNiagaraVariable Variable;
            FInputBindingError Failure;
            if (!ResolveModuleInput(*Dynamic, Key, Variable, Failure))
            {
                return false;
            }
            const auto* Item = Dynamic->GetCalledGraph()->GetScriptVariable(Variable.GetName());
            return Item && Item->GetIsStaticSwitch();
        };
        return IsStatic(A) && !IsStatic(B);
    });
    for (const auto& ChildName : Names)
    {
        const auto Value = Values->GetObjectField(ChildName);
        const TSharedPtr<FJsonObject>* Nested = nullptr;
        bool ChildChanged = false;
        if (Value->TryGetObjectField(TEXT("dynamic"), Nested))
        {
            if (!ApplyDynamicInput(System, Emitter, *Dynamic, ChildName, *Nested, Context, ChildChanged, Error))
            {
                return false;
            }
        }
        else
        {
            const FString Mode = Value->GetStringField(TEXT("mode"));
            if (Mode != TEXT("set") && Mode != TEXT("link") && Mode != TEXT("convert"))
            {
                Error = {TEXT("invalid_dynamic_input_mode"), Mode};
                return false;
            }
            if (!ApplyNativeInput(System, Emitter, *Dynamic, ChildName, Value->GetStringField(TEXT("value")),
                TEXT("ns_module_input_") + Mode, false, Context, ChildChanged, Error))
            {
                return false;
            }
        }
        Changed |= ChildChanged;
    }
    if (Changed)
    {
        NiagaraModuleStack::MarkSystemEdited(&System);
    }
    UE_LOG(LogTemp, Display, TEXT("Nexus dynamic_input asset=%s module=%s input=%s script=%s children=%d changed=%d"),
        *System.GetPathName(), *Module.GetFunctionName(), *Name, *Script->GetPathName(), Names.Num(), Changed);
    return true;
}
}

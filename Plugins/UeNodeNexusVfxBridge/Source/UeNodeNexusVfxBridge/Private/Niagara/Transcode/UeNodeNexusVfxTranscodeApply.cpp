#include "UeNodeNexusVfxTranscode.h"
#include "Inputs/NexusNiagaraInputApply.h"
#include "Niagara/Stages/NexusNiagaraStages.h"

#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UeNodeNexusBridgeJson.h"
#include "UeNodeNexusBridgeNiagaraModuleStack.h"
#include "UeNodeNexusBridgeTranscodeApi.h"
#include "UeNodeNexusNiagaraOps.h"

namespace UeNodeNexusBridge
{
using namespace Transcode;
using namespace VfxTranscode;

namespace
{
FString Str(const TSharedPtr<FJsonObject>& Op, const TCHAR* Field, const FString& Default = FString())
{
    FString Value;
    return Op->TryGetStringField(Field, Value) ? Value : Default;
}

int32 EmitterIndex(UNiagaraSystem* System, const FString& Name)
{
    const TArray<FNiagaraEmitterHandle>& Handles = System->GetEmitterHandles();
    for (int32 Index = 0; Index < Handles.Num(); ++Index)
    {
        if (Handles[Index].GetName().ToString().Equals(Name, ESearchCase::IgnoreCase))
        {
            return Index;
        }
    }
    return INDEX_NONE;
}

UNiagaraNodeOutput* StackOutput(UNiagaraSystem* System, int32 Emitter, const FString& Group, const TMap<FString, FString>& Ids)
{
    ENiagaraScriptUsage Usage;
    FGuid UsageId;
    if (Emitter == INDEX_NONE || !ResolveNiagaraStackGroup(Group, Ids, Usage, UsageId))
    {
        return nullptr;
    }
    return NiagaraModuleStack::ResolveOutputNode(&System->GetEmitterHandles()[Emitter], NiagaraModuleStack::UsageToString(Usage), UsageId);
}

int32 ModuleIndex(UNiagaraNodeOutput* Output, const FString& Guid)
{
    TArray<UNiagaraNodeFunctionCall*> Modules;
    NiagaraModuleStack::GetOrderedModules(Output, Modules);
    for (int32 Index = 0; Index < Modules.Num(); ++Index)
    {
        if (Modules[Index]->NodeGuid.ToString(EGuidFormats::DigitsWithHyphens).Equals(Guid, ESearchCase::IgnoreCase))
        {
            return Index;
        }
    }
    return INDEX_NONE;
}

TArray<FString> ModuleScriptMatches(const FString& Text)
{
    TArray<FString> Matches;
    for (TObjectIterator<UNiagaraScript> It; It; ++It)
    {
        if (It->Usage == ENiagaraScriptUsage::Module && It->GetName().Equals(Text, ESearchCase::IgnoreCase))
        {
            Matches.Add(It->GetPathName());
        }
    }
    return Matches;
}

TSharedPtr<FJsonObject> BasePayload(UNiagaraSystem* System, int32 Emitter)
{
    TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("asset_path"), System->GetPathName());
    if (Emitter != INDEX_NONE)
    {
        Payload->SetNumberField(TEXT("emitter_index"), Emitter);
    }
    return Payload;
}


}

// Re-enter an existing Niagara handler with a synthesized payload; failures become plan failures.
bool VfxTranscode::Reenter(const TCHAR* Operation, TSharedPtr<FJsonObject> (*Handler)(const FString&, const FString&, const TSharedPtr<FJsonObject>&), const TSharedPtr<FJsonObject>& Payload, int32 Index, FApplyContext& Context, TSharedPtr<FJsonObject>& OutData)
{
    Payload->SetBoolField(TEXT("dry_run"), false);
    Payload->SetBoolField(TEXT("save"), false);
    TSharedPtr<FJsonObject> Response = Handler(Operation, TEXT("transcode"), Payload);
    if (!Response.IsValid() || !Response->GetBoolField(TEXT("ok")))
    {
        const TSharedPtr<FJsonObject>* Error = nullptr;
        FString Message = Operation;
        if (Response.IsValid() && Response->TryGetObjectField(TEXT("error"), Error) && Error != nullptr)
        {
            Message = (*Error)->GetStringField(TEXT("message"));
        }
        Context.Fail(Index, TEXT("apply_failed"), Message);
        return false;
    }
    const TSharedPtr<FJsonObject>* Data = nullptr;
    OutData = Response->TryGetObjectField(TEXT("data"), Data) && Data != nullptr ? *Data : MakeShared<FJsonObject>();
    Context.bChanged = true;
    return true;
}

void VfxTranscode::ApplyNiagaraVerb(UNiagaraSystem* System, const TSharedPtr<FJsonObject>& Op, int32 Index,
    FApplyContext& Context, FInputBindingContext& Bindings)
{
    const FString Verb = Str(Op, TEXT("op"));
    FString Error;
    TSharedPtr<FJsonObject> Data;
    if (Verb == TEXT("set_asset_prop"))
    {
        if (!ImportPropertyValue(System, Str(Op, TEXT("name")), Str(Op, TEXT("value")), Error)) { Context.Fail(Index, TEXT("prop_failed"), Error); return; }
        Context.bChanged = true;
        return;
    }
    if (Verb.StartsWith(TEXT("ns_user_param_")))
    {
        if (!ApplyUserParam(System, Verb, Op, Error)) { Context.Fail(Index, TEXT("user_param_failed"), Error); return; }
        Context.bChanged = true;
        return;
    }
    if (Verb == TEXT("ns_emitter_add"))
    {
        TSharedPtr<FJsonObject> Payload = BasePayload(System, INDEX_NONE);
        const FString Parent = Str(Op, TEXT("parent"));
        // The text plan authors the stack and renderers; bootstrap modules would
        // add a second spawn/solver/render path that the document never requested.
        Payload->SetStringField(TEXT("mode"), Parent.IsEmpty() ? TEXT("empty") : TEXT("from_asset"));
        Payload->SetStringField(TEXT("source_emitter_path"), Parent);
        Payload->SetStringField(TEXT("name"), Str(Op, TEXT("name")));
        Reenter(TEXT("niagara_emitter_create"), &HandleNiagaraEmitterCreate, Payload, Index, Context, Data);
        return;
    }
    const int32 Emitter = EmitterIndex(System, Str(Op, TEXT("emitter"), Str(Op, TEXT("name"))));
    if (Emitter == INDEX_NONE)
    {
        Context.Fail(Index, TEXT("emitter_not_found"), FString::Printf(TEXT("emitter not found: %s"), *Str(Op, TEXT("emitter"), Str(Op, TEXT("name")))));
        return;
    }
    if (Verb == TEXT("ns_emitter_remove"))
    {
        System->Modify();
        System->RemoveEmitterHandle(System->GetEmitterHandles()[Emitter]);
        Context.bChanged = true;
        return;
    }
    if (Verb == TEXT("ns_emitter_prop_set"))
    {
        if (!ApplyEmitterProp(System, Emitter, Str(Op, TEXT("name")), Str(Op, TEXT("value")), Error)) { Context.Fail(Index, TEXT("prop_failed"), Error); return; }
        Context.bChanged = true;
        return;
    }
    if (Verb.StartsWith(TEXT("ns_stage_")))
    {
        if (!ApplyNiagaraStage(*System, System->GetEmitterHandles()[Emitter], Op, Context, Bindings, Error))
        {
            Context.Fail(Index, TEXT("stage_edit_failed"), Error);
        }
        return;
    }
    if (Verb.StartsWith(TEXT("ns_renderer_")))
    {
        ApplyNiagaraRenderer(System, Emitter, Op, Index, Context);
        return;
    }
    const FString Group = Str(Op, TEXT("group"));
    UNiagaraNodeOutput* Output = StackOutput(System, Emitter, Group, Context.Ids);
    if (Output == nullptr) { Context.Fail(Index, TEXT("stack_not_found"), FString::Printf(TEXT("stack not found: %s"), *Group)); return; }
    TSharedPtr<FJsonObject> Payload = BasePayload(System, Emitter);
    Payload->SetStringField(TEXT("usage"), NiagaraModuleStack::UsageToString(Output->GetUsage()));
    Payload->SetStringField(TEXT("usage_id"), Output->GetUsageId().ToString(EGuidFormats::DigitsWithHyphens));
    const FString Id = Str(Op, TEXT("id"));
    if (Verb == TEXT("ns_module_add"))
    {
        // A short name that several engine scripts answer to must not be guessed: the
        // caller spells the full path, or the plan fails with the candidates.
        const FString Requested = Str(Op, TEXT("script"));
        FString Script = Requested;
        if (!Requested.StartsWith(TEXT("/")))
        {
            const TArray<FString> Matches = ModuleScriptMatches(Requested);
            if (Matches.Num() != 1)
            {
                const FString Message = Matches.Num() > 1
                    ? FString::Printf(TEXT("module name %s matches %d scripts: %s"), *Requested, Matches.Num(), *FString::Join(Matches, TEXT(", ")))
                    : FString::Printf(TEXT("module script not found: %s"), *Requested);
                Context.Fail(Index, Matches.Num() > 1 ? TEXT("ambiguous_module") : TEXT("unknown_module"), Message);
                return;
            }
            Script = Matches[0];
        }
        Payload->SetStringField(TEXT("module_script_path"), Script);
        int32 Target = INDEX_NONE;
        Op->TryGetNumberField(TEXT("index"), Target);
        Payload->SetNumberField(TEXT("target_index"), Target);
        if (Reenter(TEXT("niagara_module_add"), &HandleNiagaraModuleAdd, Payload, Index, Context, Data))
        {
            const FString Guid = Data->GetStringField(TEXT("node_guid"));
            Context.Ids.Add(Id, Guid);
            Context.Created.Add(Id, Guid);
        }
        return;
    }
    const FString* Guid = Context.Ids.Find(Id);
    const int32 Module = Guid ? ModuleIndex(Output, *Guid) : INDEX_NONE;
    if (Module == INDEX_NONE) { Context.Fail(Index, TEXT("module_not_found"), FString::Printf(TEXT("module not found: %s"), *Id)); return; }
    Payload->SetNumberField(TEXT("module_index"), Module);
    if (Verb == TEXT("ns_module_remove"))
    {
        Reenter(TEXT("niagara_module_remove"), &HandleNiagaraModuleRemove, Payload, Index, Context, Data);
    }
    else if (Verb == TEXT("ns_module_set_enabled"))
    {
        bool bEnabled = true;
        Op->TryGetBoolField(TEXT("enabled"), bEnabled);
        Payload->SetBoolField(TEXT("enabled"), bEnabled);
        Reenter(TEXT("niagara_module_set_enabled"), &HandleNiagaraModuleSetEnabled, Payload, Index, Context, Data);
    }
    else if (Verb == TEXT("ns_module_input_set") || Verb == TEXT("ns_module_input_reset")
        || Verb == TEXT("ns_module_input_link") || Verb == TEXT("ns_module_input_convert") || Verb == TEXT("ns_module_input_dynamic"))
    {
        TArray<UNiagaraNodeFunctionCall*> Modules;
        NiagaraModuleStack::GetOrderedModules(Output, Modules);
        if (!Modules.IsValidIndex(Module))
        {
            Context.Fail(Index, TEXT("module_not_found"), TEXT("module disappeared before input apply"));
            return;
        }
        ApplyModuleInput(*System, System->GetEmitterHandles()[Emitter], *Modules[Module],
            Op, Index, Context, Bindings);
    }
    else if (Verb == TEXT("ns_module_move"))
    {
        int32 TargetIndex = INDEX_NONE;
        if (!NiagaraModuleStack::ReadIndex(Op, TEXT("index"), TargetIndex))
        {
            Context.Fail(Index, TEXT("invalid_module_index"), TEXT("module movement requires an integer final index"));
            return;
        }
        TArray<UNiagaraNodeFunctionCall*> Modules;
        NiagaraModuleStack::GetOrderedModules(Output, Modules);
        if (!Modules.IsValidIndex(Module))
        {
            Context.Fail(Index, TEXT("module_not_found"), TEXT("module disappeared before movement"));
            return;
        }
        bool bChanged = false;
        if (!NiagaraModuleStack::MoveModuleInNativeStack(*System, System->GetEmitterHandles()[Emitter],
            *Output, *Modules[Module], TargetIndex, Bindings, bChanged, Error))
        {
            Context.Fail(Index, TEXT("module_move_failed"), Error);
            return;
        }
        Context.bChanged |= bChanged;
    }
    else
    {
        Context.Fail(Index, TEXT("unsupported_verb"), FString::Printf(TEXT("%s is not supported on Niagara systems"), *Verb));
    }
}
}


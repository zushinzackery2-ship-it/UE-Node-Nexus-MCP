#include "NexusNiagaraStages.h"
#include "Binding/NexusNiagaraInputBinding.h"
#include "UeNodeNexusBridgeNiagaraModuleStack.h"
#include "UeNodeNexusBridgeTranscodeApi.h"

#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNode.h"
#include "NiagaraScript.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "UObject/UnrealType.h"
#include "ViewModels/Stack/NiagaraStackScriptItemGroup.h"

namespace UeNodeNexusBridge::VfxTranscode
{
bool CreateNiagaraStage(UNiagaraSystem& System, FNiagaraEmitterHandle& Handle,
    const TSharedPtr<FJsonObject>& Op, Transcode::FApplyContext& Context, FInputBindingContext& Bindings, FString& Error);

bool ApplyNiagaraStage(UNiagaraSystem& System, FNiagaraEmitterHandle& Handle,
    const TSharedPtr<FJsonObject>& Op, Transcode::FApplyContext& Context,
    FInputBindingContext& Bindings, FString& Error)
{
    Bindings.Reset();
    const FString Verb = Op->GetStringField(TEXT("op"));
    if (Verb == TEXT("ns_stage_add"))
    {
        return CreateNiagaraStage(System, Handle, Op, Context, Bindings, Error);
    }
    const FString Identifier = Op->GetStringField(TEXT("id"));
    const FString* Physical = Context.Ids.Find(Identifier);
    FGuid UsageId;
    auto* Data = Handle.GetEmitterData();
    if (!Data || !Physical || !FGuid::Parse(*Physical, UsageId))
    {
        Error = TEXT("stage identity is not bound to this emitter");
        return false;
    }
    UNiagaraEmitter* Emitter = Handle.GetInstance().Emitter;
    auto* Stage = Data->GetSimulationStageById(UsageId);
    auto* Event = Data->GetEventHandlerByIdUnsafe(UsageId);
    if (!Stage && !Event)
    {
        Error = TEXT("stage no longer exists on this emitter");
        return false;
    }
    if (Verb == TEXT("ns_stage_remove"))
    {
        FInputBindingError Failure;
        const auto Groups = Bindings.ResolveScriptGroups(System, Handle, Failure);
        UNiagaraStackScriptItemGroup* const* Found = Groups.FindByPredicate([UsageId](auto* Group)
        {
            return Group->GetScriptUsageId() == UsageId;
        });
        FText Reason;
        if (!Found || !(*Found)->TestCanDeleteWithMessage(Reason))
        {
            Error = Found ? Reason.ToString() : TEXT("native stage group is unavailable");
            return false;
        }
        (*Found)->Delete();
        Bindings.Reset();
        Data = Handle.GetEmitterData();
        if (Data->GetSimulationStageById(UsageId) || Data->GetEventHandlerByIdUnsafe(UsageId))
        {
            Error = TEXT("native stage removal did not remove its script identity");
            return false;
        }
    }
    else if (Verb == TEXT("ns_stage_move") && Event)
    {
        int32 Index = INDEX_NONE;
        auto& Events = Data->EventHandlerScriptProps;
        const int32 Current = Events.IndexOfByPredicate([UsageId](const auto& Item)
        {
            return Item.Script && Item.Script->GetUsageId() == UsageId;
        });
        if (!Op->TryGetNumberField(TEXT("index"), Index) || !Events.IsValidIndex(Index))
        {
            Error = TEXT("event movement requires a valid final index");
            return false;
        }
        if (Current == Index)
        {
            return true;
        }
        const auto* Parent = Data->GetParent().GetEmitterData();
        if (Parent && Parent->GetEventHandlers().ContainsByPredicate([UsageId](const auto& Item)
            { return Item.Script && Item.Script->GetUsageId() == UsageId; }))
        {
            Error = TEXT("inherited event handlers must be moved in the parent emitter");
            return false;
        }
        Emitter->Modify();
        auto Moved = Events[Current];
        Events.RemoveAt(Current);
        Events.Insert(MoveTemp(Moved), Index);
        FProperty* Property = FindFProperty<FProperty>(FVersionedNiagaraEmitterData::StaticStruct(),
            GET_MEMBER_NAME_CHECKED(FVersionedNiagaraEmitterData, EventHandlerScriptProps));
        FPropertyChangedEvent Changed(Property, EPropertyChangeType::ArrayMove);
        Emitter->PostEditChangeVersionedProperty(Changed, Handle.GetInstance().Version);
        Emitter->OnEventHandlersChanged().Broadcast();
    }
    else if (Verb == TEXT("ns_stage_move"))
    {
        int32 Index = INDEX_NONE;
        const auto Parent = Data->GetParent();
        const auto* ParentData = Parent.GetEmitterData();
        if (!Stage || !Op->TryGetNumberField(TEXT("index"), Index) || !Data->GetSimulationStages().IsValidIndex(Index))
        {
            Error = TEXT("stage movement requires a local stage and a valid final index");
            return false;
        }
        if (Data->GetSimulationStages()[Index] == Stage)
        {
            return true;
        }
        if (ParentData && ParentData->GetSimulationStageById(UsageId))
        {
            Error = TEXT("inherited simulation stages must be moved in the parent emitter");
            return false;
        }
        Emitter->Modify();
        const int32 CurrentIndex = Data->GetSimulationStages().IndexOfByKey(Stage);
        Emitter->MoveSimulationStageToIndex(Stage, Index + (CurrentIndex < Index ? 1 : 0), Handle.GetInstance().Version);
    }
    else if (Verb == TEXT("ns_stage_set_prop"))
    {
        const FString Name = Op->GetStringField(TEXT("name"));
        const FString Value = Op->GetStringField(TEXT("value"));
        Emitter->Modify();
        if (Stage && Name == TEXT("Enabled"))
        {
            if (!Value.Equals(TEXT("True"), ESearchCase::IgnoreCase) && !Value.Equals(TEXT("False"), ESearchCase::IgnoreCase))
            {
                Error = TEXT("Enabled requires True or False");
                return false;
            }
            Stage->Modify();
            Stage->SetEnabled(Value.Equals(TEXT("True"), ESearchCase::IgnoreCase));
        }
        else if (Stage)
        {
            FProperty* Property = Stage->GetClass()->FindPropertyByName(FName(*Name));
            FString BindingText;
            const bool bBinding = Property && StageBindingText(*Property, *Stage, BindingText);
            if (!(bBinding ? SetStageBinding(*Property, *Stage, Handle, Value, Error)
                : Transcode::ImportPropertyValue(Stage, Name, Value, Error)))
            {
                return false;
            }
        }
        else
        {
            FProperty* Property = FNiagaraEventScriptProperties::StaticStruct()->FindPropertyByName(FName(*Name));
            if (!Property || !Transcode::IsEditableProperty(Property))
            {
                Error = TEXT("event handler property is not editable: ") + Name;
                return false;
            }
            FNiagaraEventScriptProperties Copy = *Event;
            const TCHAR* End = Property->ImportText_InContainer(*Value, &Copy, Emitter, PPF_None);
            if (!End || !FString(End).TrimStartAndEnd().IsEmpty())
            {
                Error = TEXT("invalid event handler property value: ") + Name;
                return false;
            }
            *Event = MoveTemp(Copy);
            FPropertyChangedEvent Changed(Property);
            Emitter->PostEditChangeVersionedProperty(Changed, Handle.GetInstance().Version);
        }
    }
    else
    {
        Error = TEXT("unknown stage operation");
        return false;
    }
    Context.bChanged = true;
    UE_LOG(LogTemp, Display, TEXT("Nexus stage_edit asset=%s emitter=%s id=%s usage_id=%s op=%s"),
        *System.GetPathName(), *Handle.GetName().ToString(), *Identifier, *UsageId.ToString(), *Verb);
    return true;
}
}

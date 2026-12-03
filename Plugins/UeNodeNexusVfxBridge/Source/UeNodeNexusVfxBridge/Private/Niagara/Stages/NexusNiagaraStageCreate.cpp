#include "NexusNiagaraStages.h"
#include "Binding/NexusNiagaraInputBinding.h"
#include "UeNodeNexusBridgeTranscodeApi.h"

#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScript.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "ViewModels/Stack/NiagaraStackEmitterPropertiesGroup.h"

namespace UeNodeNexusBridge::VfxTranscode
{
bool CreateNiagaraStage(UNiagaraSystem& System, FNiagaraEmitterHandle& Handle,
    const TSharedPtr<FJsonObject>& Op, Transcode::FApplyContext& Context,
    FInputBindingContext& Bindings, FString& Error)
{
    const FString Identifier = Op->GetStringField(TEXT("id"));
    const bool bEvent = Op->GetStringField(TEXT("kind")) == TEXT("Event");
    auto* Data = Handle.GetEmitterData();
    if (!Data || Context.Ids.Contains(Identifier))
    {
        Error = TEXT("stage requires a standard emitter and a new author id");
        return false;
    }
    UClass* StageClass = nullptr;
    if (!bEvent)
    {
        const FString Name = Op->GetStringField(TEXT("class"));
        const FString Path = Name.StartsWith(TEXT("/")) ? Name : TEXT("/Script/Niagara.") + Name;
        StageClass = LoadClass<UNiagaraSimulationStageBase>(nullptr, *Path);
        if (!StageClass || StageClass->HasAnyClassFlags(CLASS_Abstract))
        {
            Error = TEXT("simulation stage requires a concrete NiagaraSimulationStageBase class");
            return false;
        }
    }
    FInputBindingError Failure;
    auto* Root = Bindings.ResolveRoot(System, Handle, Failure);
    TArray<UNiagaraStackEmitterPropertiesGroup*> Groups;
    if (Root)
    {
        Root->GetUnfilteredChildrenOfType(Groups, true);
    }
    auto* Utilities = Groups.Num() == 1 ? Groups[0]->GetAddUtilities() : nullptr;
    if (!Utilities)
    {
        Error = TEXT("native emitter stage creation is unavailable: ") + Failure.Message;
        return false;
    }
    TArray<TSharedRef<INiagaraStackItemGroupAddAction>> Actions;
    Utilities->GenerateAddActions(Actions);
    Actions.RemoveAll([bEvent, StageClass](const auto& Action)
    {
        // Niagara's category key and class-name keywords are stable source
        // identifiers; localized display names belong to the editor UI.
        return bEvent ? !Action->GetCategories().Contains(TEXT("Events"))
            : Action->GetKeywords().ToString() != StageClass->GetName();
    });
    if (Actions.Num() != 1)
    {
        Error = TEXT("native stage creation action must resolve uniquely");
        return false;
    }
    TSet<FGuid> Existing;
    for (const auto& Stage : ExportNiagaraStages(Handle))
    {
        FGuid Guid;
        FGuid::Parse(Stage->AsObject()->GetStringField(TEXT("guid")), Guid);
        Existing.Add(Guid);
    }
    Utilities->ExecuteAddAction(Actions[0], INDEX_NONE);
    FGuid Created;
    int32 Count = 0;
    for (const auto& Stage : ExportNiagaraStages(Handle))
    {
        FGuid Guid;
        FGuid::Parse(Stage->AsObject()->GetStringField(TEXT("guid")), Guid);
        if (!Existing.Contains(Guid))
        {
            Created = Guid;
            ++Count;
        }
    }
    Bindings.Reset();
    if (Count != 1)
    {
        Error = TEXT("native stage creation did not produce one new script identity");
        return false;
    }
    const FString Guid = Created.ToString(EGuidFormats::DigitsWithHyphens);
    Context.Ids.Add(Identifier, Guid);
    Context.Created.Add(Identifier, Guid);
    Context.bChanged = true;
    UE_LOG(LogTemp, Display, TEXT("Nexus stage_created asset=%s emitter=%s id=%s usage_id=%s kind=%s"),
        *System.GetPathName(), *Handle.GetName().ToString(), *Identifier, *Guid, bEvent ? TEXT("Event") : TEXT("Stage"));
    return true;
}
}

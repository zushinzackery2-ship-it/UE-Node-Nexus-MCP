#include "Misc/AutomationTest.h"

#include "Dom/JsonObject.h"
#include "Misc/ScopeExit.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "UObject/Package.h"
#include "UeNodeNexusBridgeNiagaraModuleStack.h"
#include "UeNodeNexusVfxTranscode.h"
#include "Niagara/Stages/NexusNiagaraStages.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusNiagaraStages,
    "Nexus.Niagara.Stages.AuthorAndRemove",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusNiagaraStages::RunTest(const FString& Parameters)
{
    using namespace UeNodeNexusBridge;
    const FString Name = TEXT("Stages_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Path = TEXT("/Game/Tests/Nexus/Stages/") + Name + TEXT(".") + Name;
    ON_SCOPE_EXIT
    {
        if (auto* System = FindObject<UNiagaraSystem>(nullptr, *Path))
        {
            System->GetOutermost()->SetDirtyFlag(false);
            System->ClearFlags(RF_Public | RF_Standalone);
        }
    };
    TMap<FString, FString> Ids;
    auto Op = [](const TCHAR* Verb, const TCHAR* Id, const TCHAR* Kind = TEXT("Stage"))
    {
        auto Item = MakeShared<FJsonObject>();
        Item->SetStringField(TEXT("op"), Verb);
        Item->SetStringField(TEXT("id"), Id);
        Item->SetStringField(TEXT("kind"), Kind);
        Item->SetStringField(TEXT("emitter"), TEXT("Rain"));
        Item->SetStringField(TEXT("class"), FString(Kind) == TEXT("Event") ? TEXT("EventHandler") : TEXT("NiagaraSimulationStageGeneric"));
        return Item;
    };
    auto Apply = [&](TArray<TSharedPtr<FJsonValue>> Plan)
    {
        auto Request = MakeShared<FJsonObject>();
        Request->SetStringField(TEXT("asset_path"), Path);
        Request->SetBoolField(TEXT("create"), true);
        Request->SetBoolField(TEXT("dry_run"), false);
        Request->SetBoolField(TEXT("compile"), false);
        Request->SetBoolField(TEXT("save"), false);
        Request->SetArrayField(TEXT("plan"), Plan);
        auto Map = MakeShared<FJsonObject>();
        for (const auto& Pair : Ids)
        {
            Map->SetStringField(Pair.Key, Pair.Value);
        }
        Request->SetObjectField(TEXT("ids"), Map);
        const auto Response = HandleVfxTranscodeApply(TEXT("vfx_transcode_apply"), TEXT("stages"), Request);
        if (!Response->GetBoolField(TEXT("ok")))
        {
            AddError(Response->GetObjectField(TEXT("error"))->GetStringField(TEXT("message")));
            return false;
        }
        const auto Data = Response->GetObjectField(TEXT("data"));
        for (const auto& Pair : Data->GetObjectField(TEXT("id_map"))->Values)
        {
            Ids.Add(*Pair.Key, Pair.Value->AsString());
        }
        return true;
    };
    auto Emitter = Op(TEXT("ns_emitter_add"), TEXT(""));
    Emitter->SetStringField(TEXT("name"), TEXT("Rain"));
    Emitter->SetStringField(TEXT("parent"), TEXT(""));
    if (!Apply({MakeShared<FJsonValueObject>(Emitter),
        MakeShared<FJsonValueObject>(Op(TEXT("ns_stage_add"), TEXT("first"))),
        MakeShared<FJsonValueObject>(Op(TEXT("ns_stage_add"), TEXT("second"))),
        MakeShared<FJsonValueObject>(Op(TEXT("ns_stage_add"), TEXT("collision"), TEXT("Event")))}))
    {
        return false;
    }
    auto* System = FindObject<UNiagaraSystem>(nullptr, *Path);
    auto& Handle = System->GetEmitterHandles()[0];
    FGuid First, Second, EventId;
    FGuid::Parse(Ids[TEXT("first")], First);
    FGuid::Parse(Ids[TEXT("second")], Second);
    FGuid::Parse(Ids[TEXT("collision")], EventId);
    auto* Data = Handle.GetEmitterData();
    TestEqual(TEXT("Two native simulation stages"), Data->GetSimulationStages().Num(), 2);
    TestEqual(TEXT("One native event handler"), Data->GetEventHandlers().Num(), 1);
    auto* FirstOutput = NiagaraModuleStack::ResolveOutputNode(&Handle, TEXT("ParticleSimulationStageScript"), First);
    auto* SecondOutput = NiagaraModuleStack::ResolveOutputNode(&Handle, TEXT("ParticleSimulationStageScript"), Second);
    TestTrue(TEXT("Each stage has its own output"), FirstOutput && SecondOutput && FirstOutput != SecondOutput);
    TestNull(TEXT("Ambiguous usage cannot choose the first stage"), NiagaraModuleStack::ResolveOutputNode(&Handle, TEXT("ParticleSimulationStageScript")));
    auto Address = MakeShared<FJsonObject>();
    Address->SetStringField(TEXT("usage"), TEXT("ParticleUpdateScript"));
    Address->SetStringField(TEXT("usage_id"), FGuid().ToString(EGuidFormats::DigitsWithHyphens));
    TestNotNull(TEXT("Ordinary stacks retain their zero usage id"), NiagaraModuleStack::ResolveOutputNode(&Handle, Address));
    Address->SetStringField(TEXT("usage"), TEXT("ParticleEventScript"));
    TestNull(TEXT("Explicit zero does not select a nonzero event"), NiagaraModuleStack::ResolveOutputNode(&Handle, Address));
    Address->SetStringField(TEXT("usage_id"), TEXT("malformed"));
    FGuid ParsedId;
    TestFalse(TEXT("Malformed usage id cannot become an omitted filter"), NiagaraModuleStack::ReadUsageId(Address, ParsedId));
    if (!Apply({MakeShared<FJsonValueObject>(Op(TEXT("ns_stage_add"), TEXT("other_event"), TEXT("Event")))}))
    {
        return false;
    }
    auto MoveEvent = Op(TEXT("ns_stage_move"), TEXT("other_event"), TEXT("Event"));
    MoveEvent->SetNumberField(TEXT("index"), 0);
    if (!Apply({MakeShared<FJsonValueObject>(MoveEvent)}))
    {
        return false;
    }
    TestEqual(TEXT("Event order follows its own final index"), Handle.GetEmitterData()->GetEventHandlers()[0].Script->GetUsageId().ToString(EGuidFormats::DigitsWithHyphens), Ids[TEXT("other_event")]);
    if (!Apply({MakeShared<FJsonValueObject>(Op(TEXT("ns_stage_remove"), TEXT("other_event"), TEXT("Event")))}))
    {
        return false;
    }
    auto Move = Op(TEXT("ns_stage_move"), TEXT("first"));
    Move->SetNumberField(TEXT("index"), 1);
    auto Rename = Op(TEXT("ns_stage_set_prop"), TEXT("second"));
    Rename->SetStringField(TEXT("name"), TEXT("SimulationStageName"));
    Rename->SetStringField(TEXT("value"), TEXT("Other"));
    if (!Apply({MakeShared<FJsonValueObject>(Move), MakeShared<FJsonValueObject>(Rename)}))
    {
        return false;
    }
    Data = Handle.GetEmitterData();
    TestEqual(TEXT("Forward movement uses the final index"), Data->GetSimulationStages()[1]->GetMergeId(), First);
    TestEqual(TEXT("Property targets only the named stage"), Data->GetSimulationStageById(Second)->SimulationStageName, FName(TEXT("Other")));
    if (!Apply({MakeShared<FJsonValueObject>(Op(TEXT("ns_stage_remove"), TEXT("first"))),
        MakeShared<FJsonValueObject>(Op(TEXT("ns_stage_remove"), TEXT("collision"), TEXT("Event")))}))
    {
        return false;
    }
    Data = Handle.GetEmitterData();
    TestEqual(TEXT("Sibling stage survives removal"), Data->GetSimulationStages().Num(), 1);
    TestEqual(TEXT("Sibling identity survives"), Data->GetSimulationStages()[0]->GetMergeId(), Second);
    TestTrue(TEXT("Event script and output removed"), Data->GetEventHandlers().IsEmpty()
        && !NiagaraModuleStack::ResolveOutputNode(&Handle, TEXT("ParticleEventScript"), EventId));
    return true;
}

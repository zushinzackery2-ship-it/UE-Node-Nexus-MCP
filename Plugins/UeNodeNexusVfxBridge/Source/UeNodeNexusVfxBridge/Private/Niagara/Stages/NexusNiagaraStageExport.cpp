#include "NexusNiagaraStages.h"
#include "UeNodeNexusVfxTranscode.h"
#include "UeNodeNexusBridgeTranscodeApi.h"

#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraSimulationStageBase.h"
#include "UObject/UnrealType.h"
#include "UObject/StrongObjectPtr.h"

namespace UeNodeNexusBridge::VfxTranscode
{
namespace
{
TArray<TSharedPtr<FJsonValue>> EventProperties(const FNiagaraEventScriptProperties& Event)
{
    FNiagaraEventScriptProperties Defaults;
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (TFieldIterator<FProperty> It(FNiagaraEventScriptProperties::StaticStruct()); It; ++It)
    {
        FProperty* Property = *It;
        if (!Transcode::IsEditableProperty(Property))
        {
            continue;
        }
        auto Row = MakeShared<FJsonObject>();
        FString Value, Default;
        Property->ExportTextItem_InContainer(Value, &Event, nullptr, nullptr, PPF_None);
        Property->ExportTextItem_InContainer(Default, &Defaults, nullptr, nullptr, PPF_None);
        Row->SetStringField(TEXT("name"), Property->GetName());
        Row->SetStringField(TEXT("type"), Property->GetCPPType());
        Row->SetStringField(TEXT("value"), Value);
        Row->SetStringField(TEXT("default"), Default);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}
}

TArray<TSharedPtr<FJsonValue>> ExportNiagaraStages(FNiagaraEmitterHandle& Handle)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    const auto* Data = Handle.GetEmitterData();
    if (!Data)
    {
        return Rows;
    }
    for (UNiagaraSimulationStageBase* Stage : Data->GetSimulationStages())
    {
        if (!Stage || !Stage->Script)
        {
            continue;
        }
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("kind"), TEXT("Stage"));
        Row->SetStringField(TEXT("guid"), Stage->Script->GetUsageId().ToString(EGuidFormats::DigitsWithHyphens));
        Row->SetStringField(TEXT("class"), Stage->GetClass()->GetPathName());
        Row->SetStringField(TEXT("name"), Stage->SimulationStageName.ToString());
        TStrongObjectPtr<UNiagaraSimulationStageBase> Defaults(NewObject<UNiagaraSimulationStageBase>(
            GetTransientPackage(), Stage->GetClass(), NAME_None, RF_Transient));
        auto Props = Transcode::ExportEditableProps(Stage, Defaults.Get());
        for (const auto& Item : Props)
        {
            auto PropertyRow = Item->AsObject();
            FProperty* Property = Stage->GetClass()->FindPropertyByName(FName(*PropertyRow->GetStringField(TEXT("name"))));
            FString Value, Default;
            if (Property && StageBindingText(*Property, *Stage, Value))
            {
                StageBindingText(*Property, *Defaults, Default);
                PropertyRow->SetStringField(TEXT("type"), TEXT("text"));
                PropertyRow->SetStringField(TEXT("value"), Value);
                PropertyRow->SetStringField(TEXT("default"), Default);
                PropertyRow->RemoveField(TEXT("value_schema"));
            }
        }
        auto Enabled = MakeShared<FJsonObject>();
        Enabled->SetStringField(TEXT("name"), TEXT("Enabled"));
        Enabled->SetStringField(TEXT("type"), TEXT("bool"));
        Enabled->SetStringField(TEXT("value"), Stage->bEnabled ? TEXT("True") : TEXT("False"));
        Enabled->SetStringField(TEXT("default"), TEXT("True"));
        Props.Add(MakeShared<FJsonValueObject>(Enabled));
        Row->SetArrayField(TEXT("props"), Props);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    for (const auto& Event : Data->GetEventHandlers())
    {
        if (!Event.Script)
        {
            continue;
        }
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("kind"), TEXT("Event"));
        Row->SetStringField(TEXT("guid"), Event.Script->GetUsageId().ToString(EGuidFormats::DigitsWithHyphens));
        Row->SetStringField(TEXT("class"), TEXT("EventHandler"));
        Row->SetStringField(TEXT("name"), Event.SourceEventName.IsNone() ? TEXT("event") : Event.SourceEventName.ToString());
        Row->SetArrayField(TEXT("props"), EventProperties(Event));
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}

FString NiagaraStackGroup(UNiagaraNodeOutput& Output)
{
    const auto Usage = Output.GetUsage();
    if (Usage == ENiagaraScriptUsage::ParticleEventScript || Usage == ENiagaraScriptUsage::ParticleSimulationStageScript)
    {
        return FString(Usage == ENiagaraScriptUsage::ParticleEventScript ? TEXT("Event:") : TEXT("Stage:"))
            + Output.GetUsageId().ToString(EGuidFormats::DigitsWithHyphens);
    }
    return GroupFromUsage(Usage);
}

bool ResolveNiagaraStackGroup(const FString& Group, const TMap<FString, FString>& Ids,
    ENiagaraScriptUsage& Usage, FGuid& UsageId)
{
    UsageId.Invalidate();
    if (Group.StartsWith(TEXT("Stage:")) || Group.StartsWith(TEXT("Event:")))
    {
        FString Prefix, Identifier;
        Group.Split(TEXT(":"), &Prefix, &Identifier);
        Usage = Prefix == TEXT("Stage") ? ENiagaraScriptUsage::ParticleSimulationStageScript : ENiagaraScriptUsage::ParticleEventScript;
        const FString* Physical = Ids.Find(Identifier);
        return FGuid::Parse(Physical ? *Physical : Identifier, UsageId) && UsageId.IsValid();
    }
    return UsageFromGroup(Group, Usage);
}
}

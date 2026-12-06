#include "NexusMovieRender.h"

#include "Editor.h"
#include "MoviePipelineQueueSubsystem.h"
#include "MoviePipelinePrimaryConfig.h"
#include "MoviePipelineSetting.h"
#include "UeNodeNexusBridgeJson.h"
#include "UeNodeNexusBridgeTranscodeApi.h"
#include "UObject/UnrealType.h"

namespace UeNodeNexusBridge::MovieRender
{
UMoviePipelineQueueSubsystem* Subsystem()
{
    return GEditor ? GEditor->GetEditorSubsystem<UMoviePipelineQueueSubsystem>() : nullptr;
}

bool IsBusy()
{
    auto* System = Subsystem();
    return !System || System->GetActiveExecutor() || GEditor->PlayWorld || GEditor->GetPlaySessionRequest().IsSet();
}

UMoviePipelineExecutorJob* FindJob(const FObject& Payload)
{
    FString Id;
    auto* System = Subsystem();
    if (!System || !Payload->TryGetStringField(TEXT("job_id"), Id))
    {
        return nullptr;
    }
    for (auto* Item : System->GetQueue()->GetJobs())
    {
        if (Item->GetName() == Id)
        {
            return Item;
        }
    }
    return nullptr;
}

FObject Reply(const FString& Operation, const FString& RequestId, const FObject& Data)
{
    auto Result = MakeEnvelope(Operation, RequestId, true);
    Result->SetObjectField(TEXT("data"), Data);
    return Result;
}

FObject SettingJson(UMoviePipelineSetting* Setting)
{
    auto Result = MakeShared<FJsonObject>();
    Result->SetStringField(TEXT("class_path"), Setting->GetClass()->GetPathName());
    Result->SetBoolField(TEXT("enabled"), Setting->IsEnabled());
    auto Properties = MakeShared<FJsonObject>();
    auto Schema = MakeShared<FJsonObject>();
    for (TFieldIterator<FProperty> It(Setting->GetClass()); It; ++It)
    {
        if (!Transcode::IsEditableProperty(*It)
            || It->HasAnyPropertyFlags(CPF_Transient | CPF_InstancedReference | CPF_ContainsInstancedReference))
        {
            continue;
        }
        Properties->SetStringField(It->GetName(), Transcode::ExportPropertyValue(Setting, *It));
        Schema->SetObjectField(It->GetName(), Transcode::PropertySchemaJson(*It, Setting));
    }
    Result->SetObjectField(TEXT("properties"), Properties);
    Result->SetObjectField(TEXT("schema"), Schema);
    return Result;
}

FObject JobJson(UMoviePipelineExecutorJob* Item, bool bSettings)
{
    auto Result = MakeShared<FJsonObject>();
    Result->SetStringField(TEXT("job_id"), Item->GetName());
    Result->SetStringField(TEXT("job_name"), Item->JobName);
    Result->SetStringField(TEXT("sequence_path"), Item->Sequence.ToString());
    Result->SetStringField(TEXT("map_path"), Item->Map.ToString());
    Result->SetBoolField(TEXT("enabled"), Item->IsEnabled());
    Result->SetBoolField(TEXT("consumed"), Item->IsConsumed());
    Result->SetStringField(TEXT("configuration_mode"), Item->IsUsingGraphConfiguration() ? TEXT("graph")
        : Item->IsUsingBasicConfiguration() ? TEXT("basic") : TEXT("preset"));
    Result->SetStringField(TEXT("preset_path"), GetPathNameSafe(Item->GetPresetOrigin()));
    Result->SetStringField(TEXT("graph_preset_path"), GetPathNameSafe(Item->GetGraphPreset()));
    TArray<TSharedPtr<FJsonValue>> Shots;
    for (int32 Index = 0; Index < Item->ShotInfo.Num(); ++Index)
    {
        auto Shot = MakeShared<FJsonObject>();
        Shot->SetNumberField(TEXT("index"), Index);
        Shot->SetStringField(TEXT("name"), Item->ShotInfo[Index]->OuterName);
        Shot->SetStringField(TEXT("camera"), Item->ShotInfo[Index]->InnerName);
        Shot->SetBoolField(TEXT("enabled"), Item->ShotInfo[Index]->bEnabled);
        Shots.Add(MakeShared<FJsonValueObject>(Shot));
    }
    Result->SetArrayField(TEXT("shots"), Shots);
    if (bSettings && Item->GetConfigMode() == EMoviePipelineConfigMode::Preset)
    {
        TArray<TSharedPtr<FJsonValue>> Rows;
        for (auto* Setting : Item->GetConfiguration()->GetUserSettings())
        {
            Rows.Add(MakeShared<FJsonValueObject>(SettingJson(Setting)));
        }
        Result->SetArrayField(TEXT("settings"), Rows);
    }
    return Result;
}

FObject QueueJson(bool bSettings)
{
    auto* System = Subsystem();
    auto Result = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> Jobs;
    for (auto* Item : System->GetQueue()->GetJobs())
    {
        Jobs.Add(MakeShared<FJsonValueObject>(JobJson(Item, bSettings)));
    }
    Result->SetArrayField(TEXT("jobs"), Jobs);
    Result->SetBoolField(TEXT("rendering"), System->IsRendering());
    Result->SetBoolField(TEXT("dirty"), System->IsQueueDirty());
    Result->SetStringField(TEXT("origin"), GetPathNameSafe(System->GetQueue()->GetQueueOrigin()));
    return Result;
}
}

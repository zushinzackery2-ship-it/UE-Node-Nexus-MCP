#include "NexusMovieRender.h"

#include "Level/Scene/NexusSceneProperties.h"
#include "MoviePipelinePrimaryConfig.h"
#include "MoviePipelineOutputSetting.h"
#include "MoviePipelineQueueSubsystem.h"
#include "ScopedTransaction.h"
#include "UeNodeNexusBridgeJson.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

namespace UeNodeNexusBridge::MovieRender
{
bool ValidateConfig(UMoviePipelinePrimaryConfig* Config, FString& Error)
{
    auto* Output = Config->FindSetting<UMoviePipelineOutputSetting>();
    if (!Output || Output->OutputResolution.X < 1 || Output->OutputResolution.Y < 1 || Output->OutputFrameStep < 1
        || (Output->bUseCustomFrameRate && (Output->OutputFrameRate.Numerator < 1 || Output->OutputFrameRate.Denominator < 1))
        || (Output->bUseCustomPlaybackRange && Output->CustomEndFrame <= Output->CustomStartFrame))
    {
        Error = TEXT("Output requires positive resolution/frame rate/step and end frame greater than start frame");
        return false;
    }
    for (auto* Setting : Config->GetUserSettings())
    {
        if (!Setting->IsEnabled())
        {
            continue;
        }
        Setting->ValidateState();
        if (Setting->GetValidationState() == EMoviePipelineValidationState::Errors)
        {
            Error = Setting->GetClass()->GetName();
            for (const auto& Message : Setting->GetValidationResults())
            {
                Error += TEXT(": ") + Message.ToString();
            }
            return false;
        }
    }
    return true;
}

static bool PatchSettings(UMoviePipelinePrimaryConfig* Config, const TArray<TSharedPtr<FJsonValue>>& Rows, FString& Error)
{
    for (const auto& Value : Rows)
    {
        const FObject* Row = nullptr;
        FString Path;
        if (!Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("class_path"), Path))
        {
            Error = TEXT("Each settings item requires class_path");
            return false;
        }
        UClass* Class = LoadClass<UMoviePipelineSetting>(nullptr, *Path);
        if (!Class || Class->HasAnyClassFlags(CLASS_Abstract) || !Class->GetDefaultObject<UMoviePipelineSetting>()->IsValidOnPrimary())
        {
            Error = TEXT("Unsupported primary setting class: ") + Path;
            return false;
        }
        bool bRemove = false, bEnabled = true;
        (*Row)->TryGetBoolField(TEXT("remove"), bRemove);
        auto* Setting = Config->FindSettingByClass(Class, true, true);
        if (bRemove)
        {
            if (Class == UMoviePipelineOutputSetting::StaticClass())
            {
                Error = TEXT("The required Output setting cannot be removed");
                return false;
            }
            if (Setting)
            {
                Config->RemoveSetting(Setting);
            }
            continue;
        }
        Setting = Config->FindOrAddSettingByClass(Class, true, true);
        const FObject* Properties = nullptr;
        if (!Setting || ((*Row)->TryGetObjectField(TEXT("properties"), Properties)
            && !Scene::WriteProperties(Setting, *Properties, true, Error)))
        {
            return false;
        }
        if ((*Row)->TryGetBoolField(TEXT("enabled"), bEnabled))
        {
            if (!bEnabled && !Setting->CanBeDisabled())
            {
                Error = TEXT("This setting cannot be disabled: ") + Path;
                return false;
            }
            Setting->SetIsEnabled(bEnabled);
        }
    }
    return ValidateConfig(Config, Error);
}

FObject Settings(const FString& Operation, const FString& RequestId, const FObject& Payload)
{
    auto* Item = FindJob(Payload);
    FString JobId, ClassPath;
    Payload->TryGetStringField(TEXT("job_id"), JobId);
    Payload->TryGetStringField(TEXT("setting_class"), ClassPath);
    if (!JobId.IsEmpty() && !Item)
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_job_not_found"), TEXT("Read current queue job IDs"));
    }
    if (Operation == TEXT("movie_render_settings_get"))
    {
        if (Item)
        {
            return Reply(Operation, RequestId, JobJson(Item, true));
        }
        if (!ClassPath.IsEmpty())
        {
            UClass* Class = LoadClass<UMoviePipelineSetting>(nullptr, *ClassPath);
            if (!Class || Class->HasAnyClassFlags(CLASS_Abstract))
            {
                return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("Unknown concrete MoviePipelineSetting class"));
            }
            return Reply(Operation, RequestId, SettingJson(Class->GetDefaultObject<UMoviePipelineSetting>()));
        }
        auto Data = MakeShared<FJsonObject>();
        TArray<TSharedPtr<FJsonValue>> Classes;
        for (TObjectIterator<UClass> It; It; ++It)
        {
            if (It->IsChildOf(UMoviePipelineSetting::StaticClass()) && !It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated)
                && It->GetDefaultObject<UMoviePipelineSetting>()->IsValidOnPrimary())
            {
                Classes.Add(MakeShared<FJsonValueString>(It->GetPathName()));
            }
        }
        Data->SetArrayField(TEXT("setting_classes"), Classes);
        return Reply(Operation, RequestId, Data);
    }
    if (!Item || IsBusy() || Item->GetConfigMode() != EMoviePipelineConfigMode::Preset)
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_settings_unavailable"), TEXT("Requires an idle editor and an existing traditional preset job; graph settings are authored in the graph asset"));
    }
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!Payload->TryGetArrayField(TEXT("settings"), Rows) || Rows->IsEmpty())
    {
        return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("settings must contain at least one item"));
    }
    TStrongObjectPtr<UMoviePipelinePrimaryConfig> Candidate(DuplicateObject(Item->GetConfiguration(), GetTransientPackage()));
    FString Error;
    if (!PatchSettings(Candidate.Get(), *Rows, Error))
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_invalid_settings"), Error);
    }
    bool bDryRun = false;
    Payload->TryGetBoolField(TEXT("dry_run"), bDryRun);
    if (!bDryRun)
    {
        const FScopedTransaction Transaction(NSLOCTEXT("Nexus", "SetRenderSettings", "Configure render settings"));
        Item->Modify();
        Item->SetConfiguration(Candidate.Get());
        Subsystem()->GetQueue()->SetIsDirty(true);
    }
    auto Data = JobJson(Item, true);
    Data->SetBoolField(TEXT("dry_run"), bDryRun);
    return Reply(Operation, RequestId, Data);
}
}

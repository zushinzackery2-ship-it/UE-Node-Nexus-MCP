#include "NexusMovieRender.h"

#include "Engine/World.h"
#include "LevelSequence.h"
#include "MoviePipelineBlueprintLibrary.h"
#include "MoviePipelineEditorBlueprintLibrary.h"
#include "MoviePipelinePrimaryConfig.h"
#include "MoviePipelineQueueSubsystem.h"
#include "ScopedTransaction.h"
#include "UeNodeNexusBridgeJson.h"
#include "UObject/StrongObjectPtr.h"

namespace UeNodeNexusBridge::MovieRender
{
static bool ConfigureJob(UMoviePipelineExecutorJob* Candidate, const FObject& Payload, bool bNew, FString& Error)
{
    FString SequencePath, MapPath, Name, PresetPath, GraphPath;
    Payload->TryGetStringField(TEXT("sequence_path"), SequencePath);
    Payload->TryGetStringField(TEXT("map_path"), MapPath);
    Payload->TryGetStringField(TEXT("preset_path"), PresetPath);
    Payload->TryGetStringField(TEXT("graph_preset_path"), GraphPath);
    if ((bNew && (SequencePath.IsEmpty() || MapPath.IsEmpty())) || (!PresetPath.IsEmpty() && !GraphPath.IsEmpty()))
    {
        Error = TEXT("New jobs require sequence_path and map_path; choose one preset type");
        return false;
    }
    if (!SequencePath.IsEmpty())
    {
        auto* Sequence = LoadObject<ULevelSequence>(nullptr, *SequencePath);
        if (!Sequence)
        {
            Error = TEXT("sequence_path must resolve to a LevelSequence");
            return false;
        }
        if (Candidate->Sequence != FSoftObjectPath(Sequence))
        {
            Candidate->SetSequence(FSoftObjectPath(Sequence));
        }
    }
    if (!MapPath.IsEmpty())
    {
        auto* Map = LoadObject<UWorld>(nullptr, *MapPath);
        if (!Map || Map->GetOutermost()->HasAnyPackageFlags(PKG_NewlyCreated))
        {
            Error = TEXT("map_path must resolve to a saved World asset");
            return false;
        }
        Candidate->Map = FSoftObjectPath(Map);
    }
    if (!PresetPath.IsEmpty())
    {
        auto* Preset = LoadObject<UMoviePipelinePrimaryConfig>(nullptr, *PresetPath);
        if (!Preset)
        {
            Error = TEXT("preset_path must resolve to a MoviePipelinePrimaryConfig");
            return false;
        }
        Candidate->SetConfiguration(Preset);
        Candidate->SetPresetOrigin(Preset);
        Candidate->SetConfigMode(EMoviePipelineConfigMode::Preset);
    }
    if (!GraphPath.IsEmpty())
    {
        auto* Graph = LoadObject<UMovieGraphConfig>(nullptr, *GraphPath);
        if (!Graph)
        {
            Error = TEXT("graph_preset_path must resolve to a MovieGraphConfig");
            return false;
        }
        Candidate->SetGraphPreset(Graph);
    }
    if (Payload->TryGetStringField(TEXT("job_name"), Name))
    {
        Candidate->JobName = Name;
    }
    else if (bNew)
    {
        Candidate->JobName = Candidate->Sequence.GetAssetName();
    }
    bool bEnabled = true;
    if (Payload->TryGetBoolField(TEXT("enabled"), bEnabled))
    {
        Candidate->SetIsEnabled(bEnabled);
    }
    const TArray<TSharedPtr<FJsonValue>>* Shots = nullptr;
    if (!Payload->TryGetArrayField(TEXT("shots"), Shots))
    {
        return true;
    }
    for (const auto& Value : *Shots)
    {
        const FObject* Row = nullptr;
        double Index = -1;
        if (!Value->TryGetObject(Row) || !(*Row)->TryGetNumberField(TEXT("index"), Index) || Index != FMath::FloorToDouble(Index)
            || Index < 0 || Index >= Candidate->ShotInfo.Num() || !(*Row)->TryGetBoolField(TEXT("enabled"), bEnabled))
        {
            Error = TEXT("shots requires an existing integer index and boolean enabled");
            return false;
        }
        Candidate->ShotInfo[static_cast<int32>(Index)]->bEnabled = bEnabled;
    }
    return true;
}

FObject Job(const FString& Operation, const FString& RequestId, const FObject& Payload)
{
    if (IsBusy())
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_busy"), TEXT("Job edits require an idle editor and executor"));
    }
    auto* QueueObject = Subsystem()->GetQueue();
    FString Id;
    Payload->TryGetStringField(TEXT("job_id"), Id);
    auto* Existing = FindJob(Payload);
    const bool bDelete = Operation == TEXT("movie_render_job_delete");
    if ((!Id.IsEmpty() || bDelete) && !Existing)
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_job_not_found"), TEXT("Read movie_render_queue_get for current job IDs"));
    }
    bool bDryRun = false;
    Payload->TryGetBoolField(TEXT("dry_run"), bDryRun);
    if (bDelete)
    {
        auto Data = JobJson(Existing);
        Data->SetBoolField(TEXT("deleted"), !bDryRun);
        if (!bDryRun)
        {
            const FScopedTransaction Transaction(NSLOCTEXT("Nexus", "DeleteRenderJob", "Delete render job"));
            QueueObject->Modify();
            QueueObject->DeleteJob(Existing);
        }
        return Reply(Operation, RequestId, Data);
    }
    TStrongObjectPtr<UMoviePipelineQueue> Staging(NewObject<UMoviePipelineQueue>());
    auto* Candidate = Existing ? Staging->DuplicateJob(Existing)
        : Staging->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
    if (!Existing)
    {
        UMoviePipelineEditorBlueprintLibrary::EnsureJobHasDefaultSettings(Candidate);
    }
    FString Error;
    if (!ConfigureJob(Candidate, Payload, Existing == nullptr, Error))
    {
        return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), Error);
    }
    auto Data = JobJson(Candidate, true);
    Data->SetBoolField(TEXT("dry_run"), bDryRun);
    if (!bDryRun)
    {
        const FScopedTransaction Transaction(NSLOCTEXT("Nexus", "SetRenderJob", "Configure render job"));
        QueueObject->Modify();
        auto* Published = Existing;
        if (Existing)
        {
            Existing->Modify();
            // Publish validated fields together while preserving the queue's job identity.
            if (Existing->Sequence != Candidate->Sequence)
            {
                Existing->SetSequence(Candidate->Sequence);
            }
            Existing->Map = Candidate->Map;
            Existing->JobName = Candidate->JobName;
            FString RequestedPreset;
            if (Payload->TryGetStringField(TEXT("preset_path"), RequestedPreset) && !RequestedPreset.IsEmpty())
            {
                Existing->SetConfiguration(Candidate->GetConfiguration());
                Existing->SetPresetOrigin(Candidate->GetPresetOrigin());
                Existing->SetConfigMode(EMoviePipelineConfigMode::Preset);
            }
            if (Payload->TryGetStringField(TEXT("graph_preset_path"), RequestedPreset) && !RequestedPreset.IsEmpty())
            {
                Existing->SetGraphPreset(Candidate->GetGraphPreset());
            }
            Existing->SetIsEnabled(Candidate->IsEnabled());
            for (int32 Index = 0; Index < Existing->ShotInfo.Num(); ++Index)
            {
                Existing->ShotInfo[Index]->bEnabled = Candidate->ShotInfo[Index]->bEnabled;
            }
        }
        else
        {
            Published = QueueObject->DuplicateJob(Candidate);
        }
        Data = JobJson(Published, true);
        Data->SetBoolField(TEXT("dry_run"), false);
        QueueObject->SetIsDirty(true);
        UE_LOG(LogTemp, Display, TEXT("Nexus request=%s mrq_job=%s configured"), *RequestId, *Published->GetName());
    }
    return Reply(Operation, RequestId, Data);
}
}

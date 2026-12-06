#include "NexusMovieRenderRun.h"

#include "Editor.h"
#include "Core/Warnings/NexusWarningCapture.h"
#include "HAL/PlatformProcess.h"
#include "LevelSequence.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "MoviePipelineOutputBase.h"
#include "MoviePipelinePrimaryConfig.h"
#include "MoviePipelineQueueSubsystem.h"
#include "MoviePipelineRenderPass.h"
#include "RHI.h"
#include "Serialization/JsonSerializer.h"
#include "Transport/Safety/NexusAsyncWork.h"
#include "UeNodeNexusBridgeJson.h"

namespace UeNodeNexusBridge::MovieRender
{
static bool ValidateQueue(int32& Count, FString& Error)
{
    for (auto* Item : Subsystem()->GetQueue()->GetJobs())
    {
        if (!Item->IsEnabled() || Item->IsConsumed())
        {
            continue;
        }
        ++Count;
        if (!FPackageName::DoesPackageExist(Item->Map.GetLongPackageName())
            || !LoadObject<ULevelSequence>(nullptr, *Item->Sequence.ToString()))
        {
            Error = Item->JobName + TEXT(": a saved map and valid LevelSequence are required");
            return false;
        }
        if (Item->IsUsingGraphConfiguration())
        {
            if (!Item->GetGraphPreset())
            {
                Error = Item->JobName + TEXT(": graph preset could not be loaded");
                return false;
            }
            continue;
        }
        if (Item->IsUsingBasicConfiguration())
        {
            if (!Item->GetBasicConfig())
            {
                Error = Item->JobName + TEXT(": basic configuration is missing");
                return false;
            }
            continue;
        }
        auto* Config = Item->GetConfiguration();
        if (!ValidateConfig(Config, Error))
        {
            Error = Item->JobName + TEXT(": ") + Error;
            return false;
        }
        if (!Config->FindSetting<UMoviePipelineRenderPass>() || !Config->FindSetting<UMoviePipelineOutputBase>())
        {
            Error = Item->JobName + TEXT(": enable at least one render pass and file output setting");
            return false;
        }
    }
    if (Count == 0)
    {
        Error = TEXT("The queue has no enabled, unconsumed jobs");
    }
    return Count > 0;
}

FObject Start(const FString& Operation, const FString& RequestId, const FObject& Payload)
{
    if (IsBusy() || ActiveRun || !GDynamicRHI || GUsingNullRHI)
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_busy"), TEXT("Rendering requires an idle editor with a GPU RHI"));
    }
    int32 Count = 0;
    FString Error;
    if (!ValidateQueue(Count, Error))
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_invalid_queue"), Error);
    }
    bool bDryRun = false;
    Payload->TryGetBoolField(TEXT("dry_run"), bDryRun);
    auto Data = MakeShared<FJsonObject>();
    Data->SetBoolField(TEXT("dry_run"), bDryRun);
    Data->SetBoolField(TEXT("done"), false);
    Data->SetNumberField(TEXT("job_count"), Count);
    Data->SetStringField(TEXT("state"), bDryRun ? TEXT("preview") : TEXT("queued"));
    if (bDryRun)
    {
        return Reply(Operation, RequestId, Data);
    }
    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    Data->SetStringField(TEXT("render_id"), Id);
    Data->SetStringField(TEXT("request_id"), RequestId);
    Data->SetStringField(TEXT("receipt_path"), ReceiptPath(Id));
    Data->SetStringField(TEXT("started_at"), FDateTime::UtcNow().ToIso8601());
    Data->SetNumberField(TEXT("producer_pid"), FPlatformProcess::GetCurrentProcessId());
    Data->SetNumberField(TEXT("progress"), 0);
    Data->SetNumberField(TEXT("file_count"), 0);
    Data->SetArrayField(TEXT("outputs"), {});
    Data->SetArrayField(TEXT("errors"), {});
    auto Next = MakeShared<FJsonObject>();
    Next->SetStringField(TEXT("operation"), TEXT("movie_render_status"));
    auto Args = MakeShared<FJsonObject>();
    Args->SetStringField(TEXT("render_id"), Id);
    Next->SetObjectField(TEXT("payload"), Args);
    Data->SetObjectField(TEXT("next"), Next);
    auto Run = MakeUnique<FRun>();
    Run->Receipt = Data;
    Run->RequestId = RequestId;
    Run->JobCount = Count;
    Run->LogCursor = Warnings::Journal().Cursor();
    if (!PersistRun(*Run) || !Safety::BeginAsync(RequestId, Operation))
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_start_failed"), TEXT("Could not persist render receipt or acquire editor work scope"));
    }
    Run->Executor.Reset(NewObject<UNexusMovieRenderExecutor>());
    Run->Started = Run->Executor->OnIndividualJobStarted().AddLambda([](UMoviePipelineExecutorJob* Item)
    {
        if (!ActiveRun)
        {
            return;
        }
        ActiveRun->CurrentJob = Item;
        auto* Producer = ActiveRun->Executor->GetOutputProducer();
        ActiveRun->OutputProducer = Producer;
        ActiveRun->Output = Producer->OnMoviePipelineWorkFinished().AddLambda([](FMoviePipelineOutputData Output)
        {
            if (!ActiveRun)
            {
                return;
            }
            RecordOutput(*ActiveRun, Output);
        });
        ActiveRun->Receipt->SetStringField(TEXT("state"), TEXT("rendering"));
        ActiveRun->Receipt->SetStringField(TEXT("current_job"), Item->JobName);
        PersistRun(*ActiveRun);
    });
    Run->Errored = Run->Executor->OnExecutorErrored().AddLambda([](UMoviePipelineExecutorBase*, UMoviePipeline*, bool bFatal, FText Message)
    {
        if (!ActiveRun)
        {
            return;
        }
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("message"), Message.ToString());
        Row->SetBoolField(TEXT("fatal"), bFatal);
        auto Errors = ActiveRun->Receipt->GetArrayField(TEXT("errors"));
        Errors.Add(MakeShared<FJsonValueObject>(Row));
        ActiveRun->Receipt->SetArrayField(TEXT("errors"), Errors);
        if (bFatal)
        {
            ActiveRun->Failure = TEXT("mrq_executor_error");
        }
        UE_LOG(LogTemp, Warning, TEXT("Nexus request=%s mrq fatal=%d error=%s"), *ActiveRun->RequestId, bFatal, *Message.ToString());
        PersistRun(*ActiveRun);
    });
    Run->Finished = Run->Executor->OnExecutorFinished().AddLambda([](UMoviePipelineExecutorBase*, bool bSuccess)
    {
        if (ActiveRun)
        {
            ActiveRun->bFinished = true;
            ActiveRun->bSucceeded = bSuccess;
            ActiveRun->Receipt->SetStringField(TEXT("state"), TEXT("finalizing"));
        }
    });
    ActiveRun = MoveTemp(Run);
    BeginRunTicker();
    return Reply(Operation, RequestId, Data);
}

FObject Status(const FString& Operation, const FString& RequestId, const FObject& Payload)
{
    FString Id;
    FGuid Parsed;
    if (!Payload->TryGetStringField(TEXT("render_id"), Id) || !FGuid::ParseExact(Id, EGuidFormats::Digits, Parsed))
    {
        return MakeOperationError(Operation, RequestId, TEXT("invalid_request"), TEXT("render_id must be the 32-digit ID returned by movie_render_start"));
    }
    if (ActiveRun && ActiveRun->Receipt->GetStringField(TEXT("render_id")) == Id)
    {
        return Reply(Operation, RequestId, ActiveRun->Receipt);
    }
    FString Text;
    FObject Data;
    if (!FFileHelper::LoadFileToString(Text, *ReceiptPath(Id)) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Data))
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_render_not_found"), TEXT("No render receipt exists for this project and ID"));
    }
    if (!Data->GetBoolField(TEXT("done")))
    {
        Data->SetStringField(TEXT("state"), TEXT("interrupted"));
        Data->SetBoolField(TEXT("done"), true);
        Data->SetBoolField(TEXT("success"), false);
        Data->SetStringField(TEXT("error_code"), TEXT("mrq_producer_unavailable"));
    }
    return Reply(Operation, RequestId, Data);
}

FObject Cancel(const FString& Operation, const FString& RequestId, const FObject& Payload)
{
    FString Id;
    Payload->TryGetStringField(TEXT("render_id"), Id);
    if (!ActiveRun || ActiveRun->Receipt->GetStringField(TEXT("render_id")) != Id)
    {
        return MakeOperationError(Operation, RequestId, TEXT("mrq_render_not_active"), TEXT("Only the active Nexus render can be cancelled"));
    }
    ActiveRun->bCancelRequested = true;
    ActiveRun->Receipt->SetBoolField(TEXT("cancel_requested"), true);
    PersistRun(*ActiveRun);
    return Reply(Operation, RequestId, ActiveRun->Receipt);
}
}

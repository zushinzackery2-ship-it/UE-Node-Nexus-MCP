#include "NexusMovieRenderRun.h"

#include "Containers/Ticker.h"
#include "Core/Warnings/NexusWarningCapture.h"
#include "Editor.h"
#include "Misc/DateTime.h"
#include "MoviePipelineQueueSubsystem.h"
#include "Transport/Safety/NexusAsyncWork.h"
#include "Transport/UeNodeNexusBridgeRequestDispatch.h"

namespace UeNodeNexusBridge::MovieRender
{
TUniquePtr<FRun> ActiveRun;
static FTSTicker::FDelegateHandle RunTicker;

static void FinishRun()
{
    FRun& Run = *ActiveRun;
    if (!Run.bSucceeded && Run.Failure.IsEmpty() && !Run.bCancelRequested)
    {
        Run.Failure = TEXT("mrq_executor_failed");
    }
    if (Run.bSucceeded && !Run.bCancelRequested && Run.Receipt->GetNumberField(TEXT("file_count")) == 0 && Run.Failure.IsEmpty())
    {
        Run.Failure = TEXT("mrq_no_output");
    }
    const bool bSuccess = Run.bSucceeded && !Run.bCancelRequested && Run.Failure.IsEmpty();
    Run.Receipt->SetStringField(TEXT("state"), Run.bCancelRequested ? TEXT("cancelled") : bSuccess ? TEXT("completed") : TEXT("failed"));
    Run.Receipt->SetBoolField(TEXT("done"), true);
    Run.Receipt->SetBoolField(TEXT("success"), bSuccess);
    Run.Receipt->SetStringField(TEXT("error_code"), Run.Failure);
    Run.Receipt->SetStringField(TEXT("finished_at"), FDateTime::UtcNow().ToIso8601());
    bool bDropped = false;
    Run.Receipt->SetArrayField(TEXT("log_messages"), Warnings::Journal().Window(Run.LogCursor, bDropped));
    Run.Receipt->SetBoolField(TEXT("log_messages_truncated"), bDropped);
    if (bSuccess)
    {
        Run.Receipt->SetNumberField(TEXT("progress"), 1.0);
    }
    PersistRun(Run);
    UE_LOG(LogTemp, Display, TEXT("Nexus request=%s mrq state=%s error=%s"),
        *Run.RequestId, *Run.Receipt->GetStringField(TEXT("state")), *Run.Failure);
    Safety::FinishAsync(Run.RequestId, bSuccess && Run.Failure.IsEmpty(), Run.Failure);
    Run.Executor->OnIndividualJobStarted().Remove(Run.Started);
    if (Run.OutputProducer.IsValid())
    {
        Run.OutputProducer->OnMoviePipelineWorkFinished().Remove(Run.Output);
    }
    Run.Executor->OnExecutorErrored().Remove(Run.Errored);
    Run.Executor->OnExecutorFinished().Remove(Run.Finished);
    ActiveRun.Reset();
}

static bool TickRun(float)
{
    if (!ActiveRun)
    {
        return false;
    }
    if (IsBridgeDispatchActive() || !Safety::EngineBusyReason().IsEmpty())
    {
        return true;
    }
    FRun& Run = *ActiveRun;
    if (Run.bFinished && !GEditor->PlayWorld && !GEditor->GetPlaySessionRequest().IsSet())
    {
        FinishRun();
        return false;
    }
    if (!Run.bStarted)
    {
        if (Run.bCancelRequested)
        {
            FinishRun();
            return false;
        }
        Run.bStarted = true;
        Run.Receipt->SetStringField(TEXT("state"), TEXT("starting"));
        Subsystem()->RenderQueueWithExecutorInstance(Run.Executor.Get());
    }
    if ((Run.bCancelRequested || !Run.Failure.IsEmpty()) && !Run.bCancelSent && !Run.bFinished)
    {
        Run.bCancelSent = true;
        Run.Receipt->SetStringField(TEXT("state"), TEXT("cancelling"));
        Run.Executor->CancelAllJobs();
    }
    const float Current = Run.CurrentJob.IsValid() && !Run.bFinished ? Run.CurrentJob->GetStatusProgress() : 0.f;
    Run.Receipt->SetNumberField(TEXT("progress"), FMath::Clamp((Run.CompletedJobs + Current) / Run.JobCount, 0.f, 1.f));
    Run.Receipt->SetNumberField(TEXT("completed_jobs"), Run.CompletedJobs);
    Run.Receipt->SetStringField(TEXT("updated_at"), FDateTime::UtcNow().ToIso8601());
    PersistRun(Run);
    return true;
}

void BeginRunTicker()
{
    RunTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickRun), 1.0f);
}

void Stop()
{
    FTSTicker::GetCoreTicker().RemoveTicker(RunTicker);
    RunTicker.Reset();
    if (!ActiveRun)
    {
        return;
    }
    ActiveRun->Failure = TEXT("mrq_editor_shutdown");
    // Shutdown records interruption; normal cancellation waits for UE's callbacks.
    FinishRun();
}
}

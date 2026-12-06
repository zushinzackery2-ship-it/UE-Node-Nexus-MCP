#pragma once

#include "NexusMovieRender.h"
#include "NexusMovieRenderExecutor.h"
#include "UObject/StrongObjectPtr.h"

namespace UeNodeNexusBridge::MovieRender
{
struct FRun
{
    TStrongObjectPtr<UNexusMovieRenderExecutor> Executor;
    TWeakObjectPtr<UMoviePipelineBase> OutputProducer;
    TWeakObjectPtr<UMoviePipelineExecutorJob> CurrentJob;
    FObject Receipt;
    FString RequestId;
    FString Failure;
    bool bStarted = false;
    bool bCancelRequested = false;
    bool bCancelSent = false;
    bool bFinished = false;
    bool bSucceeded = false;
    int32 CompletedJobs = 0;
    int32 JobCount = 0;
    int64 LogCursor = 0;
    FDelegateHandle Started;
    FDelegateHandle Output;
    FDelegateHandle Errored;
    FDelegateHandle Finished;
};

extern TUniquePtr<FRun> ActiveRun;
FString ReceiptPath(const FString& Id);
bool PersistRun(FRun& Run);
void RecordOutput(FRun& Run, const FMoviePipelineOutputData& Output);
void BeginRunTicker();
}

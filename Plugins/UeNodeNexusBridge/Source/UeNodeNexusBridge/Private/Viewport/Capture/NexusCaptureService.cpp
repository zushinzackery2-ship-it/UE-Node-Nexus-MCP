#include "NexusCapture.h"

#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Diagnostics/Viewport/NexusViewportState.h"
#include "Diagnostics/Viewport/NexusViewportShaderPhase.h"
#include "Diagnostics/Viewport/NexusViewportDiagnosticsLog.h"
#include "Engine/GameViewportClient.h"
#include "Transport/Safety/NexusAsyncWork.h"
#include "Transport/UeNodeNexusBridgeRequestDispatch.h"
#include "UnrealClient.h"

namespace UeNodeNexusBridge::Capture
{
struct FJob
{
    TSharedPtr<FJsonObject> Receipt;
    FString Target;
    FString RequestId;
    double Deadline = 0;
    double NextDraw = 0;
    int32 DrawRequests = 0;
    bool bShowUi = false;
    bool bSubmitted = false;
    bool bProcessed = false;
    bool bRetainScope = false;
    TSharedPtr<FJsonObject> Phase;
    FViewport* Viewport = nullptr;
};

static TUniquePtr<FJob> Active;
static FTSTicker::FDelegateHandle Ticker;
static FDelegateHandle Processed;
static FDelegateHandle Rendered;

static void Finish(const FString& Code)
{
    if (!Active)
    {
        return;
    }
    const FString RequestId = Active->RequestId;
    const FString Path = Active->Receipt->GetStringField(TEXT("file_path"));
    if (FScreenshotRequest::GetFilename() == Path)
    {
        FScreenshotRequest::Reset();
    }
    FString Failure = Code;
    FString Digest;
    int32 Width = 0, Height = 0;
    if (Failure.IsEmpty() && !VerifyImage(Path, Width, Height, &Digest))
    {
        Failure = TEXT("capture_invalid_image");
    }
    if (Failure.IsEmpty() && !Active->bShowUi
        && (Width != Active->Receipt->GetIntegerField(TEXT("requested_width"))
            || Height != Active->Receipt->GetIntegerField(TEXT("requested_height"))))
    {
        Failure = TEXT("capture_size_mismatch");
    }
    Active->Receipt->SetStringField(TEXT("state"), Failure.IsEmpty() ? TEXT("completed") : TEXT("failed"));
    Active->Receipt->SetStringField(TEXT("error_code"), Failure);
    Active->Receipt->SetStringField(TEXT("finished_at"), FDateTime::UtcNow().ToIso8601());
    Active->Receipt->SetBoolField(TEXT("exists"), Failure.IsEmpty());
    Active->Receipt->SetNumberField(TEXT("width"), Width);
    Active->Receipt->SetNumberField(TEXT("height"), Height);
    Active->Receipt->SetStringField(TEXT("sha1"), Digest);
    Active->Receipt->SetNumberField(TEXT("size_bytes"), IFileManager::Get().FileSize(*Path));
    if (!WriteReceipt(Active->Receipt))
    {
        Failure = TEXT("capture_journal_failed");
        UE_LOG(LogTemp, Error, TEXT("Nexus request=%s capture receipt could not be persisted"), *RequestId);
    }
    UE_LOG(LogNexusViewportDiagnostics, Display, TEXT("capture request=%s state=%s reason=%s file=%s"),
        *RequestId, Failure.IsEmpty() ? TEXT("completed") : TEXT("failed"), *Failure, *Path);
    FScreenshotRequest::OnScreenshotRequestProcessed().Remove(Processed);
    UGameViewportClient::OnViewportRendered().Remove(Rendered);
    Processed.Reset();
    Rendered.Reset();
    const bool bRetainScope = Active->bRetainScope;
    Active.Reset();
    if (!bRetainScope)
    {
        Safety::FinishAsync(RequestId, Failure.IsEmpty(), Failure);
    }
}

static void OnRendered(FViewport* Viewport)
{
    if (!Active || Active->bSubmitted || IsBridgeDispatchActive() || !Safety::EngineBusyReason().IsEmpty())
    {
        return;
    }
    if (Viewport != Active->Viewport)
    {
        return;
    }
    TSharedPtr<FJsonObject> State;
    if (Active->Phase.IsValid())
    {
        State = Diagnostics::ReadPrimaryViewport();
        if (!State->GetBoolField(TEXT("available")))
        {
            return;
        }
        for (const auto& Requested : Active->Phase->Values)
        {
            double Observed = 0;
            if (!State->TryGetNumberField(Requested.Key, Observed) || Observed != Requested.Value->AsNumber())
            {
                return;
            }
        }
    }
    if (FScreenshotRequest::IsScreenshotRequested() || GIsHighResScreenshot || GIsDumpingMovie)
    {
        Finish(TEXT("capture_external_busy"));
        return;
    }
    const FString Path = Active->Receipt->GetStringField(TEXT("file_path"));
    Active->Receipt->SetStringField(TEXT("state"), TEXT("rendering"));
    Active->Receipt->SetNumberField(TEXT("engine_frame"), GFrameCounter);
    const FIntPoint Size = Viewport->GetRenderTargetTextureSizeXY();
    Active->Receipt->SetNumberField(TEXT("requested_width"), Size.X);
    Active->Receipt->SetNumberField(TEXT("requested_height"), Size.Y);
    Active->Receipt->SetNumberField(TEXT("previous_crop_width"), GScreenshotResolutionX);
    Active->Receipt->SetNumberField(TEXT("previous_crop_height"), GScreenshotResolutionY);
    // Freeze the actual producing view at submission. Reading it on a later
    // completion tick can accidentally bind the image to a newer rendered frame.
    if (!Diagnostics::AppendViewportRenderReceipt(Active->Receipt))
    {
        Finish(TEXT("capture_producer_mismatch"));
        return;
    }
    if (State.IsValid())
    {
        Active->Receipt->SetObjectField(TEXT("render_state"), State);
    }
    if (!WriteReceipt(Active->Receipt))
    {
        Finish(TEXT("capture_journal_failed"));
        return;
    }
    Active->bSubmitted = true;
    Active->NextDraw = 0;
    Active->DrawRequests = 0;
    Processed = FScreenshotRequest::OnScreenshotRequestProcessed().AddLambda([]()
    {
        if (Active)
        {
            Active->bProcessed = true;
        }
    });
    FScreenshotRequest::RequestScreenshot(Path, Active->bShowUi, false);
    // Match UGameViewportClient::HandleScreenshotCommand: normal screenshots also
    // use these globals as a crop rectangle, including after a viewport resize.
    GScreenshotResolutionX = Size.X;
    GScreenshotResolutionY = Size.Y;
}

static bool Tick(float Delta)
{
    if (!Active)
    {
        return false;
    }
    if (Active->bProcessed)
    {
        Finish(FString());
        return false;
    }
    FString Resolved;
    FLevelEditorViewportClient* LevelClient = nullptr;
    if (ResolveViewport(Active->Target, Resolved, LevelClient) != Active->Viewport)
    {
        Finish(TEXT("capture_viewport_changed"));
        return false;
    }
    const FString Path = Active->Receipt->GetStringField(TEXT("file_path"));
    const double Now = FPlatformTime::Seconds();
    if (Now >= Active->Deadline)
    {
        Finish(Active->bSubmitted ? TEXT("capture_write_timeout") : TEXT("capture_no_frame_rendered"));
        return false;
    }
    if (Active->bSubmitted && FScreenshotRequest::GetFilename() != Path)
    {
        Finish(TEXT("capture_request_replaced"));
        return false;
    }
    if (LevelClient && Now >= Active->NextDraw && Active->DrawRequests < 32
        && !IsBridgeDispatchActive() && Safety::EngineBusyReason().IsEmpty())
    {
        auto CurrentState = MakeShared<FJsonObject>();
        if (!ReadViewportState(*Active->Viewport, LevelClient, *CurrentState))
        {
            Finish(TEXT("capture_viewport_not_drawable"));
            return false;
        }
        if (!CurrentState->GetBoolField(TEXT("realtime")))
        {
            ++Active->DrawRequests;
            Active->NextDraw = Now + 0.1;
            // CoreTicker runs after viewport ticks. Render only the admitted target if normal draw has not picked it up.
            DrawLevelViewport(*LevelClient);
        }
    }
    return Active.IsValid();
}

TSharedPtr<FJsonObject> Submit(const FString& RequestId, const FString& BaseName,
    const FString& Target, bool bShowUi, double Timeout, bool bDryRun, FString& Error, bool bRetainScope,
    const TSharedPtr<FJsonObject>& Phase, TSharedPtr<FJsonObject>* ErrorDetails)
{
    const bool bAdmissionValid = bRetainScope ? Safety::Holds(RequestId) : Safety::AsyncBusyReason().IsEmpty();
    if (!IsInGameThread() || Active || !bAdmissionValid
        || FScreenshotRequest::IsScreenshotRequested() || GIsHighResScreenshot || GIsDumpingMovie)
    {
        Error = TEXT("capture_busy");
        return nullptr;
    }
    FString Resolved;
    FLevelEditorViewportClient* LevelClient = nullptr;
    FViewport* Viewport = ResolveViewport(Target, Resolved, LevelClient);
    if (!Viewport)
    {
        Error = TEXT("viewport_unavailable");
        return nullptr;
    }
    const auto Receipt = MakeReceipt(RequestId, BaseName, Resolved, bDryRun);
    if (!ReadViewportState(*Viewport, LevelClient, *Receipt))
    {
        Error = TEXT("capture_viewport_not_drawable");
        if (ErrorDetails)
        {
            *ErrorDetails = Receipt;
        }
        return nullptr;
    }
    Receipt->SetStringField(TEXT("scheduling"), TEXT("target_normal_draw"));
    if (Phase.IsValid())
    {
        Receipt->SetObjectField(TEXT("requested_phase"), Phase);
    }
    if (bDryRun)
    {
        return Receipt;
    }
    if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Receipt->GetStringField(TEXT("file_path"))), true) || !WriteReceipt(Receipt))
    {
        Error = TEXT("capture_journal_failed");
        return nullptr;
    }
    if (!bRetainScope && !Safety::BeginAsync(RequestId, TEXT("viewport_capture")))
    {
        Error = TEXT("capture_busy");
        Receipt->SetStringField(TEXT("state"), TEXT("failed"));
        Receipt->SetStringField(TEXT("error_code"), Error);
        WriteReceipt(Receipt);
        return nullptr;
    }
    Active = MakeUnique<FJob>();
    Active->Receipt = Receipt;
    Active->RequestId = RequestId;
    Active->Target = Target;
    Active->bShowUi = bShowUi;
    Active->bRetainScope = bRetainScope;
    Active->Phase = Phase;
    Active->Viewport = Viewport;
    // Identity data for the completion receipt must be current even for a plain
    // capture, so the extension binds on every admitted job.
    Diagnostics::BindViewportShaderPhase(Viewport);
    Active->Deadline = FPlatformTime::Seconds() + Timeout;
    Rendered = UGameViewportClient::OnViewportRendered().AddStatic(&OnRendered);
    Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick));
    InvalidateLevelViewport(LevelClient);
    Active->NextDraw = FPlatformTime::Seconds() + 0.1;
    UE_LOG(LogNexusViewportDiagnostics, Display, TEXT("capture request=%s state=queued target=%s timeout=%.3f"),
        *RequestId, *Resolved, Timeout);
    return MakeShared<FJsonObject>(*Receipt);
}

void Stop()
{
    FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
    Finish(TEXT("capture_interrupted"));
}
}

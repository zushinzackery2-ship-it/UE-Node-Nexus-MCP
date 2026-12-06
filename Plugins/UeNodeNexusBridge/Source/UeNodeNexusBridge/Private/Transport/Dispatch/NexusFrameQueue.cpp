#include "NexusFrameQueue.h"

#include "Editor.h"
#include "HAL/Event.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"
#include "NexusLifecycle.h"
#include "Performance/MaxTickRateHandlerModule.h"
#include "Transport/UeNodeNexusBridgeRequestDispatch.h"
#include "UeNodeNexusBridgeJson.h"

namespace UeNodeNexusBridge
{
namespace
{
struct FQueuedRequest
{
    TSharedPtr<FJsonObject> Request;
    TSharedPtr<TPromise<FString>> Promise;
    TFunction<void()> Notify;
};
FCriticalSection Mutex;
TArray<FQueuedRequest> QueuedRequests;
FDelegateHandle FrameHandle;
FDelegateHandle ThrottleHandle;
TUniquePtr<FEventRef> FrameWake;
bool bAccepting = false;
bool bPumping = false;

bool IsExclusiveFrame(const TSharedPtr<FJsonObject>& Request)
{
    static const TSet<FString> Exclusive =
    {
        TEXT("level_open"), TEXT("editor_save_all"), TEXT("transcode_apply"), TEXT("vfx_transcode_apply"),
        TEXT("scene_apply"), TEXT("asset_compile"), TEXT("asset_save"), TEXT("editor_request_exit")
    };
    return Exclusive.Contains(Request->GetStringField(TEXT("operation")));
}

bool NeedsEditorFrames()
{
    FScopeLock Lock(&Mutex);
    return !QueuedRequests.IsEmpty();
}

class FBridgeBackgroundTickRate final : public IMaxTickRateHandlerModule
{
public:
    virtual void Initialize() override {}
    virtual void SetEnabled(bool bInEnabled) override { bEnabled = bInEnabled; }
    virtual bool GetEnabled() override { return bEnabled; }
    virtual bool GetAvailable() override { return FrameWake.IsValid(); }
    virtual void SetFlags(uint32) override {}
    virtual uint32 GetFlags() override { return 0; }

    virtual bool HandleMaxTickRate(float DesiredMaxTickRate) override
    {
        // UEditorEngine intentionally runs at 3 Hz when throttled in the background.
        constexpr float BackgroundTickRate = 3.0f;
        if (!bEnabled || !GEditor || !FrameWake || GEditor->bUseFixedFrameRate
            || DesiredMaxTickRate != BackgroundTickRate || FPlatformApplicationMisc::IsThisApplicationForeground())
        {
            return false;
        }
        if (NeedsEditorFrames())
        {
            return true;
        }
        if (!GEditor->ShouldThrottleCPUUsage())
        {
            return false;
        }
        const double Deadline = FApp::GetLastTime() + 1.0 / BackgroundTickRate;
        while (true)
        {
            const double RemainingMs = (Deadline - FPlatformTime::Seconds()) * 1000.0;
            if (RemainingMs <= 0.0 || NeedsEditorFrames() || !GEditor->ShouldThrottleCPUUsage())
            {
                return true;
            }
            // Preserve the engine's message pump cadence for focus and drag events.
            (*FrameWake)->Wait(static_cast<uint32>(FMath::Clamp(FMath::CeilToInt(RemainingMs), 1, 5)));
            FPlatformApplicationMisc::PumpMessages(true);
        }
    }

private:
    bool bEnabled = true;
};

FBridgeBackgroundTickRate BackgroundTickRateHandler;

void CompleteFrameRequest(const FQueuedRequest& Item, FString Response)
{
    Item.Promise->SetValue(MoveTemp(Response));
    if (Item.Notify)
    {
        Item.Notify();
    }
}

FString Reject(const TSharedPtr<FJsonObject>& Request, const FString& Reason)
{
    const FString Id = Request->GetStringField(TEXT("request_id"));
    auto Response = MakeEnvelope(Request->GetStringField(TEXT("operation")), Id, false);
    auto Error = UeNodeNexusBridge::MakeError(FString(TEXT("bridge_busy")), FString(TEXT("editor frame queue cannot admit the request")));
    Error->SetStringField(TEXT("busy_reason"), Reason);
    Response->SetObjectField(TEXT("error"), Error);
    NexusLifecycle::Complete(Id, false, TEXT("bridge_busy"), false);
    return SerializeJsonObjectToString(Response);
}
}

TFuture<FString> EnqueueBridgeRequest(const TSharedPtr<FJsonObject>& Request, TFunction<void()> Notify)
{
    auto Promise = MakeShared<TPromise<FString>>();
    auto Future = Promise->GetFuture();
    FString Reason;
    {
        FScopeLock Lock(&Mutex);
        if (bAccepting && QueuedRequests.Num() < 32)
        {
            QueuedRequests.Add(
                {Request, Promise, MoveTemp(Notify)});
            (*FrameWake)->Trigger();
            return Future;
        }
        Reason = bAccepting ? TEXT("frame_queue_full") : TEXT("frame_queue_stopped");
    }
    CompleteFrameRequest({Request, Promise, MoveTemp(Notify)}, Reject(Request, Reason));
    return Future;
}

void PumpRequestQueue()
{
    check(IsInGameThread());
    if (bPumping || IsBridgeDispatchActive())
    {
        return;
    }
    // OnBeginFrame runs before world ticking. TaskGraph pumping during a world
    // tick, GC, shader wait or modal dialog cannot execute a queued mutation.
    TGuardValue<bool> Guard(bPumping, true);
    const double Deadline = FPlatformTime::Seconds() + 0.008;
    bool bDispatched = false;
    do
    {
        FQueuedRequest Item;
        bool bExclusive = false;
        {
            FScopeLock Lock(&Mutex);
            if (!bAccepting || QueuedRequests.IsEmpty())
            {
                return;
            }
            bExclusive = IsExclusiveFrame(QueuedRequests[0].Request);
            if (bDispatched && bExclusive)
            {
                return;
            }
            Item = MoveTemp(QueuedRequests[0]);
            QueuedRequests.RemoveAt(0, 1, EAllowShrinking::No);
        }
        CompleteFrameRequest(Item, DispatchParsedRequest(Item.Request));
        bDispatched = true;
        if (bExclusive)
        {
            return;
        }
    } while (FPlatformTime::Seconds() < Deadline);
}

void StartRequestQueue()
{
    check(IsInGameThread());
    FScopeLock Lock(&Mutex);
    check(!bAccepting);
    FrameWake = MakeUnique<FEventRef>(EEventMode::AutoReset);
    bAccepting = true;
    FrameHandle = FCoreDelegates::OnBeginFrame.AddStatic(&PumpRequestQueue);
    if (GEditor)
    {
        auto Delegate = UEditorEngine::FShouldDisableCPUThrottling::CreateStatic(&NeedsEditorFrames);
        ThrottleHandle = Delegate.GetHandle();
        GEditor->ShouldDisableCPUThrottlingDelegates.Add(MoveTemp(Delegate));
    }
    IModularFeatures::Get().RegisterModularFeature(IMaxTickRateHandlerModule::GetModularFeatureName(), &BackgroundTickRateHandler);
}

void StopRequestQueue()
{
    check(IsInGameThread());
    IModularFeatures::Get().UnregisterModularFeature(IMaxTickRateHandlerModule::GetModularFeatureName(), &BackgroundTickRateHandler);
    FCoreDelegates::OnBeginFrame.Remove(FrameHandle);
    if (GEditor && ThrottleHandle.IsValid())
    {
        GEditor->ShouldDisableCPUThrottlingDelegates.RemoveAll([](const auto& Delegate) { return Delegate.GetHandle() == ThrottleHandle; });
        ThrottleHandle.Reset();
    }
    TArray<FQueuedRequest> Cancelled;
    {
        FScopeLock Lock(&Mutex);
        bAccepting = false;
        Cancelled = MoveTemp(QueuedRequests);
        FrameWake.Reset();
    }
    for (const auto& Item : Cancelled)
    {
        CompleteFrameRequest(Item, Reject(Item.Request, TEXT("frame_queue_stopped")));
    }
}
}

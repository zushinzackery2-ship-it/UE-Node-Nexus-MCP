#include "UeNodeNexusBridgeNamedPipeIo.h"

#include "Dispatch/NexusFrameQueue.h"
#include "UeNodeNexusBridgeRequestDispatch.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace UeNodeNexusBridge
{
bool ReadNamedPipeExact(
    void* PipeHandle,
    void* IoEventHandle,
    void* StopEventHandle,
    FThreadSafeBool& Stopping,
    uint8* Buffer,
    uint32 NumBytes)
{
#if PLATFORM_WINDOWS
    const HANDLE Pipe = static_cast<HANDLE>(PipeHandle);
    const HANDLE IoEvent = static_cast<HANDLE>(IoEventHandle);
    const HANDLE StopEvent = static_cast<HANDLE>(StopEventHandle);
    uint32 Total = 0;
    while (Total < NumBytes)
    {
        if (Stopping)
        {
            return false;
        }

        OVERLAPPED Overlapped;
        FMemory::Memzero(Overlapped);
        ResetEvent(IoEvent);
        Overlapped.hEvent = IoEvent;

        DWORD Read = 0;
        if (!ReadFile(Pipe, Buffer + Total, NumBytes - Total, &Read, &Overlapped))
        {
            const DWORD Error = GetLastError();
            if (Error != ERROR_IO_PENDING)
            {
                return false;
            }

            HANDLE WaitHandles[2] = {IoEvent, StopEvent};
            if (WaitForMultipleObjects(2, WaitHandles, false, INFINITE) != WAIT_OBJECT_0)
            {
                CancelIoEx(Pipe, &Overlapped);
                GetOverlappedResult(Pipe, &Overlapped, &Read, true);
                return false;
            }
            if (!GetOverlappedResult(Pipe, &Overlapped, &Read, false))
            {
                return false;
            }
        }

        if (Read == 0)
        {
            return false;
        }
        Total += Read;
    }
    return true;
#else
    return false;
#endif
}

bool WriteNamedPipeAll(
    void* PipeHandle,
    void* IoEventHandle,
    void* StopEventHandle,
    FThreadSafeBool& Stopping,
    const uint8* Buffer,
    uint32 NumBytes)
{
#if PLATFORM_WINDOWS
    const HANDLE Pipe = static_cast<HANDLE>(PipeHandle);
    const HANDLE IoEvent = static_cast<HANDLE>(IoEventHandle);
    const HANDLE StopEvent = static_cast<HANDLE>(StopEventHandle);
    uint32 Total = 0;
    while (Total < NumBytes)
    {
        if (Stopping)
        {
            return false;
        }

        OVERLAPPED Overlapped;
        FMemory::Memzero(Overlapped);
        ResetEvent(IoEvent);
        Overlapped.hEvent = IoEvent;

        DWORD Written = 0;
        if (!WriteFile(Pipe, Buffer + Total, NumBytes - Total, &Written, &Overlapped))
        {
            const DWORD Error = GetLastError();
            if (Error != ERROR_IO_PENDING)
            {
                return false;
            }

            HANDLE WaitHandles[2] = {IoEvent, StopEvent};
            if (WaitForMultipleObjects(2, WaitHandles, false, INFINITE) != WAIT_OBJECT_0)
            {
                CancelIoEx(Pipe, &Overlapped);
                GetOverlappedResult(Pipe, &Overlapped, &Written, true);
                return false;
            }
            if (!GetOverlappedResult(Pipe, &Overlapped, &Written, false))
            {
                return false;
            }
        }
        Total += Written;
    }
    return true;
#else
    return false;
#endif
}

bool DispatchNamedPipeRequest(
    const FString& Body,
    void* PipeHandle,
    void* StopEventHandle,
    FThreadSafeBool& Stopping,
    FString& OutResponse)
{
    TSharedPtr<FJsonObject> Request;
    uint32 Peer = 0;
#if PLATFORM_WINDOWS
    ULONG NativePeer = 0;
    if (!GetNamedPipeClientProcessId(PipeHandle, &NativePeer))
    {
        return false;
    }
    Peer = NativePeer;
#endif
#if PLATFORM_WINDOWS
    struct FCompletionEvent
    {
        HANDLE Handle = CreateEvent(nullptr, true, false, nullptr);
        ~FCompletionEvent()
        {
            if (Handle)
            {
                CloseHandle(Handle);
            }
        }
    };
    const auto Completion = MakeShared<FCompletionEvent, ESPMode::ThreadSafe>();
    if (!Completion->Handle)
    {
        UE_LOG(LogTemp, Error, TEXT("Nexus could not allocate a request completion event"));
        return false;
    }
    if (!PrepareBridgeRequest(Body, Request, OutResponse, Peer))
    {
        return true;
    }
    auto Future = EnqueueBridgeRequest(Request, [Completion] { SetEvent(Completion->Handle); });
    const HANDLE Handles[] = {static_cast<HANDLE>(StopEventHandle), Completion->Handle};
    if (WaitForMultipleObjects(UE_ARRAY_COUNT(Handles), Handles, false, INFINITE) == WAIT_OBJECT_0 + 1 && !Stopping)
    {
        OutResponse = Future.Get();
        return true;
    }
#endif
    return false;
}

void AwaitNamedPipePeerClose(
    void* PipeHandle,
    void* IoEventHandle,
    void* StopEventHandle,
    FThreadSafeBool& Stopping)
{
    // The framed client closes after reading the entire response. Holding this
    // connection until EOF preserves buffered output without an uncancellable
    // FlushFileBuffers. The overlapped read is interrupted by the stop event.
    uint8 ExtraByte = 0;
    if (ReadNamedPipeExact(PipeHandle, IoEventHandle, StopEventHandle, Stopping, &ExtraByte, 1))
    {
        UE_LOG(LogTemp, Warning, TEXT("Nexus pipe client sent extra data after its single request"));
    }
}
}

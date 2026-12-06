#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformTime.h"
#include "LevelEditorViewport.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Transport/Safety/NexusAsyncWork.h"
#include "UnrealClient.h"
#include "Viewport/Capture/NexusCapture.h"

namespace UeNodeNexusBridge::Capture
{
struct FNonRealtimeCaptureCheck
{
    FAutomationTestBase* Test;
    FLevelEditorViewportClient* Client;
    FViewport* Viewport;
    FVector Location;
    FRotator Rotation;
    double Deadline;
    bool bPriorRealtime;
    bool bHadFocus;
    FString Path;
    FString Receipt;
    FString Request;
};

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FCheckNonRealtimeCapture, FNonRealtimeCaptureCheck, Check);

bool FCheckNonRealtimeCapture::Update()
{
    if (Safety::Holds(Check.Request) && FPlatformTime::Seconds() < Check.Deadline)
    {
        return false;
    }
    FString Resolved;
    FLevelEditorViewportClient* Client = nullptr;
    FViewport* Viewport = ResolveViewport(TEXT("level"), Resolved, Client);
    if (Check.Client != Client || Check.Viewport != Viewport)
    {
        Check.Test->AddError(TEXT("level viewport changed during capture"));
        return true;
    }
    if (Safety::Holds(Check.Request))
    {
        Stop();
        Check.Test->AddError(TEXT("non-realtime capture did not finish"));
    }
    FString Source;
    TSharedPtr<FJsonObject> Receipt;
    if (FFileHelper::LoadFileToString(Source, *Check.Receipt)
        && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Receipt) && Receipt)
    {
        Check.Test->TestEqual(TEXT("capture state"), Receipt->GetStringField(TEXT("state")), FString(TEXT("completed")));
        Check.Test->TestFalse(TEXT("producer is non-realtime"), Receipt->GetBoolField(TEXT("realtime")));
    }
    else
    {
        Check.Test->AddError(TEXT("capture completion receipt missing"));
    }
    int32 Width = 0, Height = 0;
    Check.Test->TestTrue(TEXT("verified PNG"), VerifyImage(Check.Path, Width, Height));
    Check.Test->TestTrue(TEXT("same camera location"), Client->GetViewLocation().Equals(Check.Location));
    Check.Test->TestTrue(TEXT("same camera rotation"), Client->GetViewRotation().Equals(Check.Rotation));
    Check.Test->TestEqual(TEXT("same focus"), Viewport->HasFocus(), Check.bHadFocus);
    Check.Test->TestFalse(TEXT("realtime still disabled"), Client->IsRealtime());
    Client->SetRealtime(Check.bPriorRealtime);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusNonRealtimeCapture, "Nexus.Viewport.NonRealtimeCapture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusNonRealtimeCapture::RunTest(const FString& Parameters)
{
    if (FParse::Param(FCommandLine::Get(), TEXT("nullrhi")))
    {
        AddInfo(TEXT("Visible RHI required for this capture test"));
        return true;
    }
    FString Resolved;
    FLevelEditorViewportClient* Client = nullptr;
    FViewport* Viewport = ResolveViewport(TEXT("level"), Resolved, Client);
    if (!TestNotNull(TEXT("level viewport"), Viewport) || !TestNotNull(TEXT("level viewport client"), Client))
    {
        return false;
    }
    FNonRealtimeCaptureCheck Check{this, Client, Viewport, Client->GetViewLocation(), Client->GetViewRotation(),
        FPlatformTime::Seconds() + 15, Client->IsRealtime(), Viewport->HasFocus(),
        FString(), FString(), TEXT("nexus-test-non-realtime-capture")};
    Client->SetRealtime(false);
    FString Error;
    const auto Receipt = Submit(Check.Request, TEXT("NexusNonRealtime"), TEXT("level"), false, 12, false, Error);
    if (!Receipt)
    {
        Client->SetRealtime(Check.bPriorRealtime);
        AddError(FString::Printf(TEXT("capture admission failed: %s"), *Error));
        return false;
    }
    Check.Path = Receipt->GetStringField(TEXT("file_path"));
    Check.Receipt = Receipt->GetStringField(TEXT("receipt_path"));
    ADD_LATENT_AUTOMATION_COMMAND(FCheckNonRealtimeCapture(Check));
    return true;
}
}
#endif

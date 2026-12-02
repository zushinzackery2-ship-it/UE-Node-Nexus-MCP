#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Diagnostics/NexusAssetCompilation.h"
#include "Engine/DataAsset.h"
#include "UeNodeNexusBridgeDataAsset.h"
#include "UObject/StrongObjectPtr.h"

using namespace UeNodeNexusBridge;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusAssetCompileRoute,
    "Nexus.Issues29.Compilation.DomainRegistration",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusAssetCompileRoute::RunTest(const FString& Parameters)
{
    TStrongObjectPtr<UUeNodeNexusBridgeDataAsset> Asset(NewObject<UUeNodeNexusBridgeDataAsset>());
    TestFalse(TEXT("data-only asset is unsupported without a compiler"), CollectAssetCompileDiagnostics(Asset.Get(), Asset->GetPathName(), false).bSupported);
    int32 Requests = 0;
    const auto Handler = [&Requests](UObject* Object, const FString& Path, bool bRun)
    {
        FBridgeAssetCompileDiagnostics Result;
        Result.bSupported = true;
        Result.bRan = bRun;
        Result.bOk = true;
        Result.State = TEXT("ready");
        Result.AssetClass = Object->GetClass()->GetPathName();
        Requests += bRun ? 1 : 0;
        return Result;
    };
    const auto ClassPath = UDataAsset::StaticClass()->GetClassPathName();
    TestTrue(TEXT("domain compiler registers"), RegisterAssetCompileHandler(ClassPath, Handler));
    TestFalse(TEXT("duplicate ownership is rejected"), RegisterAssetCompileHandler(ClassPath, Handler));
    const auto Compiled = CollectAssetCompileDiagnostics(Asset.Get(), Asset->GetPathName(), false);
    TestTrue(TEXT("derived asset reaches its registered domain compiler"), Compiled.bSupported && Compiled.bRan && Compiled.bOk);
    const auto Inspected = InspectAssetDiagnostics(Asset.Get(), Asset->GetPathName());
    TestTrue(TEXT("passive diagnostics use the same domain without requesting compile"), Inspected.bSupported && !Inspected.bRan && Inspected.bOk);
    TestEqual(TEXT("only explicit compile requested work"), Requests, 1);
    UnregisterAssetCompileHandler(ClassPath);
    TestFalse(TEXT("unloaded domain no longer receives requests"), CollectAssetCompileDiagnostics(Asset.Get(), Asset->GetPathName(), false).bSupported);
    return true;
}
#endif

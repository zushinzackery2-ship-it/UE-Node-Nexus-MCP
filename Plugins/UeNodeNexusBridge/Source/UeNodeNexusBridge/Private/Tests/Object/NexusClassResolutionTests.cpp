#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Object/NexusClassResolution.h"
#include "Assets/Creation/UeNodeNexusBridgeAssetCreateHelpers.h"
#include "Components/ActorComponent.h"
#include "UeNodeNexusBridgeDataAsset.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

using namespace UeNodeNexusBridge;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusClassAlias,
    "Nexus.Issues29.ClassAliases.CreateAndValidate",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusClassAlias::RunTest(const FString& Parameters)
{
    const auto* Class = UUeNodeNexusBridgeDataAsset::StaticClass();
    TestTrue(TEXT("registered DataAsset alias resolves"), ResolveClassByNameOrPath(Class->GetName()) == Class);
    TestTrue(TEXT("canonical DataAsset path resolves"), ResolveClassByNameOrPath(Class->GetPathName()) == Class);
    TestEqual(TEXT("component alias shares the resolver"), ResolveClassByNameOrPath(TEXT("ActorComponent")), UActorComponent::StaticClass());
    TestNull(TEXT("unknown alias is rejected"), ResolveClassByNameOrPath(TEXT("NexusMissingClassAlias29")));
    FString Error;
    TestTrue(TEXT("supported alias passes creation admission"), CheckAssetCreate(TEXT("data_asset"), TEXT(""), Class->GetName(), TEXT(""), Error));
    TStrongObjectPtr<UPackage> Package(CreatePackage(*(TEXT("/Game/NexusAlias_") + FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    TStrongObjectPtr<UObject> Created(CreateDataAsset(Package.Get(), TEXT("Data"), Class->GetName()));
    TestTrue(TEXT("creation uses the exact admitted class"), Created.IsValid() && Created->GetClass() == Class);
    if (Created.IsValid())
    {
        Created->ClearFlags(RF_Public | RF_Standalone);
        Created->MarkAsGarbage();
    }
    Package->SetDirtyFlag(false);
    return true;
}
#endif

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Landscape.h"
#include "LandscapeDataAccess.h"
#include "LandscapeEditLayer.h"
#include "LandscapeInfo.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "UeNodeNexusBridgeJson.h"
#include "UeNodeNexusBridgeOperations.h"

namespace UeNodeNexusBridge
{
namespace
{
const TCHAR* LandscapeFixtureMap = TEXT("/Game/NexusHeightRegionFixture");
const TCHAR* LandscapeBenchmarkMap = TEXT("/Game/NexusHeightBenchmarkFixture");

FString LandscapeFixtureFile(const TCHAR* Name = LandscapeFixtureMap)
{
    return FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(
        Name, FPackageName::GetMapPackageExtension()));
}

TSharedRef<FJsonObject> RegionPayload(const ALandscape& Landscape)
{
    auto Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("actor_path"), Landscape.GetPathName());
    Payload->SetStringField(TEXT("edit_layer"), TEXT("NexusTestSculpt"));
    auto Region = MakeShared<FJsonObject>();
    Region->SetNumberField(TEXT("min_x"), 62);
    Region->SetNumberField(TEXT("min_y"), 62);
    Region->SetNumberField(TEXT("max_x"), 64);
    Region->SetNumberField(TEXT("max_y"), 64);
    Payload->SetObjectField(TEXT("region"), Region);
    return Payload;
}

void CheckCompositeHeight(FAutomationTestBase& Test, ALandscape& Landscape)
{
    auto Payload = RegionPayload(Landscape);
    Payload->RemoveField(TEXT("edit_layer"));
    const auto Composite = HandleLandscapeHeightRegionGet(TEXT("landscape_height_region_get"), TEXT("landscape-composite"), Payload);
    if (Test.TestTrue(TEXT("composite height is ready"), Composite->GetBoolField(TEXT("ok"))))
    {
        const auto& Samples = Composite->GetObjectField(TEXT("data"))->GetArrayField(TEXT("samples"));
        Test.TestEqual(TEXT("composite contains the new height"), Samples[4]->AsNumber(), 33024.0);
    }
    else
    {
        Test.AddError(Composite->GetObjectField(TEXT("error"))->GetStringField(TEXT("message")));
    }
    FHitResult Hit;
    const bool bHit = Landscape.GetWorld()->LineTraceSingleByChannel(Hit, FVector(6300, 6300, 10000), FVector(6300, 6300, 4000), ECC_Visibility);
    Test.TestTrue(TEXT("collision uses the edited shared vertex"), bHit && Hit.GetActor() == &Landscape && FMath::IsNearlyEqual(Hit.Location.Z, 5200.0, 2.0));
    auto* Component = Landscape.GetLandscapeInfo()->XYtoComponentMap.FindRef(FIntPoint::ZeroValue);
    if (Test.TestNotNull(TEXT("component holding the edge normal"), Component))
    {
        FLandscapeComponentDataInterface Read(Component, 0, false);
        FVector X, Y, Normal;
        Read.GetLocalTangentVectors(62, 63, X, Y, Normal);
        Test.TestTrue(TEXT("composite normal tilts away from the raised vertex"), Normal.X < -0.1 && Normal.Z > 0.0);
    }
}
}

DEFINE_LATENT_AUTOMATION_COMMAND_FOUR_PARAMETER(FRunLandscapeRegionCheck,
    FAutomationTestBase*, Test, ALandscape*, Landscape, double, Deadline, bool, bSave);

bool FRunLandscapeRegionCheck::Update()
{
    UWorld* World = Landscape->GetWorld();
    if (!Landscape->IsUpToDate())
    {
        if (FPlatformTime::Seconds() < Deadline)
        {
            return false;
        }
        Test->AddError(TEXT("fixture Landscape never completed its initial layer merge"));
        World->DestroyActor(Landscape);
        return true;
    }
    if (bSave && !Test->TestTrue(TEXT("save baseline map"), FEditorFileUtils::SaveMap(World, LandscapeFixtureFile())))
    {
        return true;
    }
    auto Payload = RegionPayload(*Landscape);
    const auto Before = HandleLandscapeHeightRegionGet(TEXT("landscape_height_region_get"), TEXT("landscape-before"), Payload);
    if (!Test->TestTrue(TEXT("initial height samples available"), Before->GetBoolField(TEXT("ok"))))
    {
        Test->AddError(Before->GetObjectField(TEXT("error"))->GetStringField(TEXT("message")));
        World->DestroyActor(Landscape);
        return true;
    }
    const auto Original = Before->GetObjectField(TEXT("data"));
    auto Samples = Original->GetArrayField(TEXT("samples"));
    Samples[4] = MakeShared<FJsonValueNumber>(33024);
    Payload->SetArrayField(TEXT("samples"), Samples);
    Payload->SetStringField(TEXT("expected_revision"), Original->GetStringField(TEXT("revision")));
    Payload->SetBoolField(TEXT("save"), bSave);
    const auto Written = HandleLandscapeHeightRegionSet(TEXT("landscape_height_region_set"), TEXT("landscape-write"), Payload);
    if (!Test->TestTrue(TEXT("height set reported success"), Written->GetBoolField(TEXT("ok"))))
    {
        Test->AddError(Written->GetObjectField(TEXT("error"))->GetStringField(TEXT("message")));
        World->DestroyActor(Landscape);
        return true;
    }
    Test->TestEqual(TEXT("all shared-vertex components affected"), Written->GetObjectField(TEXT("data"))->GetArrayField(TEXT("affected_components")).Num(), 4);
    if (bSave)
    {
        const auto& Data = Written->GetObjectField(TEXT("data"));
        Test->TestTrue(TEXT("the edited heightmap package was saved"), Data->GetBoolField(TEXT("saved"))
            && Data->GetArrayField(TEXT("saved_packages")).ContainsByPredicate([](const auto& Row) { return Row->AsString() == LandscapeFixtureMap; }));
    }
    const auto After = HandleLandscapeHeightRegionGet(TEXT("landscape_height_region_get"), TEXT("landscape-after"), Payload);
    if (Test->TestTrue(TEXT("updated layer is readable"), After->GetBoolField(TEXT("ok"))))
    {
        const auto& Observed = After->GetObjectField(TEXT("data"))->GetArrayField(TEXT("samples"));
        for (int32 Index = 0; Index < Samples.Num(); ++Index)
        {
            Test->TestEqual(TEXT("selected vertex changed and neighbors retained"), Observed[Index]->AsNumber(), Samples[Index]->AsNumber());
        }
    }
    CheckCompositeHeight(*Test, *Landscape);
    if (!bSave)
    {
        World->DestroyActor(Landscape);
    }
    return true;
}

DEFINE_LATENT_AUTOMATION_COMMAND_THREE_PARAMETER(FCheckSavedLandscapeRegion,
    FAutomationTestBase*, Test, ALandscape*, Landscape, double, Deadline);

bool FCheckSavedLandscapeRegion::Update()
{
    if (Landscape->IsUpToDate())
    {
        CheckCompositeHeight(*Test, *Landscape);
        const auto Layer = HandleLandscapeHeightRegionGet(TEXT("landscape_height_region_get"), TEXT("cold-layer"), RegionPayload(*Landscape));
        if (Test->TestTrue(TEXT("saved source layer is readable"), Layer->GetBoolField(TEXT("ok"))))
        {
            Test->TestEqual(TEXT("saved layer retains edited sample"), Layer->GetObjectField(TEXT("data"))->GetArrayField(TEXT("samples"))[4]->AsNumber(), 33024.0);
        }
        return true;
    }
    if (FPlatformTime::Seconds() < Deadline)
    {
        return false;
    }
    Test->AddError(TEXT("loaded landscape update did not settle"));
    return true;
}

DEFINE_LATENT_AUTOMATION_COMMAND_FOUR_PARAMETER(FBenchmarkLandscapeRegion,
    FAutomationTestBase*, Test, ALandscape*, Landscape, double, Deadline, FString, Output);

bool FBenchmarkLandscapeRegion::Update()
{
    if (!Landscape->IsUpToDate())
    {
        if (FPlatformTime::Seconds() < Deadline)
        {
            return false;
        }
        Test->AddError(TEXT("benchmark Landscape did not initialize"));
        return true;
    }
    if (!Test->TestTrue(TEXT("save baseline benchmark map"), FEditorFileUtils::SaveMap(Landscape->GetWorld(), LandscapeFixtureFile(LandscapeBenchmarkMap))))
    {
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Measurements;
    for (int32 Side : {64, 256})
    {
        for (int32 Repeat = 0; Repeat <= 5; ++Repeat)
        {
            constexpr int32 Start = 250;
            auto Payload = RegionPayload(*Landscape);
            auto Region = MakeShared<FJsonObject>();
            Region->SetNumberField(TEXT("min_x"), Start);
            Region->SetNumberField(TEXT("min_y"), Start);
            Region->SetNumberField(TEXT("max_x"), Start + Side - 1);
            Region->SetNumberField(TEXT("max_y"), Start + Side - 1);
            Payload->SetObjectField(TEXT("region"), Region);
            const double StartRead = FPlatformTime::Seconds();
            const auto Before = HandleLandscapeHeightRegionGet(TEXT("landscape_height_region_get"), TEXT("bench-read"), Payload);
            const double ReadMs = (FPlatformTime::Seconds() - StartRead) * 1000.0;
            if (!Test->TestTrue(TEXT("benchmark read succeeds"), Before->GetBoolField(TEXT("ok"))))
            {
                Test->AddError(Before->GetObjectField(TEXT("error"))->GetStringField(TEXT("message")));
                return true;
            }
            const auto& BeforeData = Before->GetObjectField(TEXT("data"));
            const double Height = 33100.0 + Side + Repeat;
            TArray<TSharedPtr<FJsonValue>> Samples;
            Samples.Init(MakeShared<FJsonValueNumber>(Height), Side * Side);
            Payload->SetArrayField(TEXT("samples"), Samples);
            Payload->SetStringField(TEXT("expected_revision"), BeforeData->GetStringField(TEXT("revision")));
            Payload->SetBoolField(TEXT("save"), true);
            const auto Result = HandleLandscapeHeightRegionSet(TEXT("landscape_height_region_set"), TEXT("bench-write"), Payload);
            if (!Test->TestTrue(TEXT("benchmark edit and save succeed"), Result->GetBoolField(TEXT("ok"))))
            {
                Test->AddError(Result->GetObjectField(TEXT("error"))->GetStringField(TEXT("message")));
                return true;
            }
            const auto& Data = Result->GetObjectField(TEXT("data"));
            Test->TestTrue(TEXT("benchmark samples changed and saved"), Data->GetBoolField(TEXT("applied")) && Data->GetBoolField(TEXT("saved")));
            const auto Row = Data->GetObjectField(TEXT("timing_ms"));
            Row->SetNumberField(TEXT("side"), Side);
            Row->SetNumberField(TEXT("repeat"), Repeat);
            Row->SetNumberField(TEXT("read"), ReadMs);
            Row->SetNumberField(TEXT("process_peak_physical_bytes"), FPlatformMemory::GetStats().PeakUsedPhysical);
            Measurements.Add(MakeShared<FJsonValueObject>(Row));
        }
    }
    auto Report = MakeShared<FJsonObject>();
    Report->SetNumberField(TEXT("landscape_vertices_per_side"), 1009);
    Report->SetArrayField(TEXT("samples"), Measurements);
    Test->TestTrue(TEXT("write native region performance samples"), FFileHelper::SaveStringToFile(SerializeJsonObjectToString(Report), *Output));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusLandscapeRegionHeight, "Nexus.Level.Landscape.HeightRegion",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusLandscapeRegionHeight::RunTest(const FString& Parameters)
{
    if (FParse::Param(FCommandLine::Get(), TEXT("nullrhi")))
    {
        AddInfo(TEXT("Landscape edit layer readback requires a rendering RHI"));
        return true;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("NexusLandscapeColdRead")))
    {
        if (!TestTrue(TEXT("load saved Landscape map from disk"), FEditorFileUtils::LoadMap(LandscapeFixtureFile(), false, false)))
        {
            return false;
        }
        TActorIterator<ALandscape> Landscapes(GEditor->GetEditorWorldContext().World());
        if (!TestTrue(TEXT("saved Landscape actor exists"), bool(Landscapes)))
        {
            return false;
        }
        ADD_LATENT_AUTOMATION_COMMAND(FCheckSavedLandscapeRegion(this, *Landscapes, FPlatformTime::Seconds() + 20.0));
        return true;
    }
    FString BenchmarkFile;
    const bool bBenchmark = FParse::Value(FCommandLine::Get(), TEXT("NexusLandscapeBenchmark="), BenchmarkFile);
    const bool bSave = bBenchmark || FParse::Param(FCommandLine::Get(), TEXT("NexusLandscapeSavedFixture"));
    UWorld* World = GEditor ? (bSave ? GEditor->NewMap() : GEditor->GetEditorWorldContext().World()) : nullptr;
    if (!TestNotNull(TEXT("editor world"), World))
    {
        return false;
    }
    auto* Landscape = World->SpawnActor<ALandscape>(FVector(0, 0, 5000), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("temporary landscape"), Landscape))
    {
        return false;
    }
    Landscape->SetActorScale3D(FVector(100, 100, 100));
    const int32 Side = bBenchmark ? 1009 : 127;
    TMap<FGuid, TArray<uint16>> Heights;
    Heights.Add(FGuid()).Init(32768, Side * Side);
    TMap<FGuid, TArray<FLandscapeImportLayerInfo>> Weights;
    Weights.Add(FGuid());
    Landscape->Import(FGuid::NewGuid(), 0, 0, Side - 1, Side - 1, bBenchmark ? 2 : 1, 63, Heights, TEXT(""), Weights,
        ELandscapeImportAlphamapType::Additive, {});
    const int32 Layer = Landscape->CreateLayer(TEXT("NexusTestSculpt"), ULandscapeEditLayer::StaticClass());
    if (!TestTrue(TEXT("an ordinary layer can be created"), Layer >= 0))
    {
        World->DestroyActor(Landscape);
        return false;
    }
    Landscape->ForceUpdateLayersContent();
    if (bBenchmark)
    {
        ADD_LATENT_AUTOMATION_COMMAND(FBenchmarkLandscapeRegion(this, Landscape, FPlatformTime::Seconds() + 30.0, BenchmarkFile));
    }
    else
    {
        ADD_LATENT_AUTOMATION_COMMAND(FRunLandscapeRegionCheck(this, Landscape, FPlatformTime::Seconds() + 20.0, bSave));
    }
    return true;
}
}
#endif

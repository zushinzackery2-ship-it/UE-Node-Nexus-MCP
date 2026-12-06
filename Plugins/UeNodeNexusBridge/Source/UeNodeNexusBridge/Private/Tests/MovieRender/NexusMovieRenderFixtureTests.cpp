#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Camera/CameraActor.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "LevelSequence.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "MovieScene.h"
#include "MovieSceneObjectBindingID.h"
#include "MoviePipelinePrimaryConfig.h"
#include "MoviePipelineOutputSetting.h"
#include "MoviePipelineDeferredPasses.h"
#include "MoviePipelineImageSequenceOutput.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "Tests/AutomationEditorCommon.h"
#include "UeNodeNexusBridgeTranscodeApi.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusMovieRenderFixtureTest, "Nexus.MovieRender.Fixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusMovieRenderFixtureTest::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("NexusMovieRenderFixture")))
    {
        return true;
    }
    UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
    auto* Mesh = World->SpawnActor<AStaticMeshActor>(FVector(0, 0, 50), FRotator::ZeroRotator);
    Mesh->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    auto* Light = World->SpawnActor<ADirectionalLight>(FVector(0, 0, 400), FRotator(-35, -30, 0));
    Light->GetLightComponent()->SetMobility(EComponentMobility::Movable);
    Light->GetLightComponent()->SetIntensity(5);
    auto* Camera = World->SpawnActor<ACameraActor>(FVector(-400, 0, 140), FRotator(-12, 0, 0));
    const FString MapName = TEXT("/Game/NexusMovieRender/RenderMap");
    const FString MapFile = FPackageName::LongPackageNameToFilename(MapName, FPackageName::GetMapPackageExtension());
    if (!TestTrue(TEXT("fixture map saved"), FEditorFileUtils::SaveMap(World, MapFile)))
    {
        return false;
    }
    UPackage* Package = CreatePackage(TEXT("/Game/NexusMovieRender/Sequence"));
    auto* Sequence = NewObject<ULevelSequence>(Package, TEXT("Sequence"), RF_Public | RF_Standalone | RF_Transactional);
    Sequence->Initialize();
    auto* Scene = Sequence->GetMovieScene();
    Scene->SetDisplayRate(FFrameRate(24, 1));
    Scene->SetTickResolutionDirectly(FFrameRate(24000, 1));
    Scene->SetPlaybackRange(0, 4000);
    const FGuid CameraId = Scene->AddPossessable(TEXT("Camera"), ACameraActor::StaticClass());
    Sequence->BindPossessableObject(CameraId, *Camera, World);
    auto* Track = Scene->AddTrack<UMovieSceneCameraCutTrack>();
    auto* Cut = CastChecked<UMovieSceneCameraCutSection>(Track->CreateNewSection());
    Cut->SetRange(TRange<FFrameNumber>(0, 4000));
    Cut->SetCameraBindingID(UE::MovieScene::FRelativeObjectBindingID(CameraId));
    Track->AddSection(*Cut);
    FAssetRegistryModule::AssetCreated(Sequence);
    Sequence->MarkPackageDirty();
    FString Error;
    TestTrue(TEXT("fixture sequence saved"), UeNodeNexusBridge::Transcode::SavePackageDirect(Sequence, Error));
    auto* PresetPackage = CreatePackage(TEXT("/Game/NexusMovieRender/Preset"));
    auto* Preset = NewObject<UMoviePipelinePrimaryConfig>(PresetPackage, TEXT("Preset"), RF_Public | RF_Standalone);
    Preset->FindOrAddSettingByClass(UMoviePipelineDeferredPassBase::StaticClass());
    Preset->FindOrAddSettingByClass(UMoviePipelineImageSequenceOutput_PNG::StaticClass());
    Preset->FindSetting<UMoviePipelineOutputSetting>()->OutputResolution = FIntPoint(320, 180);
    FAssetRegistryModule::AssetCreated(Preset);
    Preset->MarkPackageDirty();
    TestTrue(TEXT("fixture preset saved"), UeNodeNexusBridge::Transcode::SavePackageDirect(Preset, Error));
    return !HasAnyErrors();
}
#endif

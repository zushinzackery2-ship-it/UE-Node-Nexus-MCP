#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialExpressionConstant2Vector.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Engine/Texture2D.h"
#include "Diagnostics/Compilation/UeNodeNexusBridgeCompilation.h"
#include "Tests/Material/Preview/NexusPreviewRender.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusHlslTexture,
    "Nexus.Hlsl.TextureRgbaGpu",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FNexusHlslTexture::RunTest(const FString& Parameters)
{
    using namespace UeNodeNexusBridge;
    FString Asset;
    if (!FParse::Value(FCommandLine::Get(), TEXT("NexusHlslAsset="), Asset))
    {
        AddInfo(TEXT("Specify NexusHlslAsset to verify generated texture sampling"));
        return true;
    }
    auto* Function = LoadObject<UMaterialFunction>(nullptr, TEXT("/Game/Hlsl/MF_Texture.MF_Texture"));
    if (!TestNotNull(TEXT("Generated texture function loads from disk"), Function))
    {
        return false;
    }
    TStrongObjectPtr<UTexture2D> Texture(UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8));
    Texture->SRGB = false;
    Texture->Filter = TF_Nearest;
    Texture->CompressionSettings = TC_VectorDisplacementmap;
    auto& Mip = Texture->GetPlatformData()->Mips[0];
    auto* Color = static_cast<FColor*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
    *Color = FColor(51, 102, 153, 64);
    Mip.BulkData.Unlock();
    Texture->UpdateResource();
    TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>());
    Material->SetShadingModel(MSM_Unlit);
    auto* Object = CastChecked<UMaterialExpressionTextureObject>(
        UMaterialEditingLibrary::CreateMaterialExpression(Material.Get(), UMaterialExpressionTextureObject::StaticClass()));
    Object->Texture = Texture.Get();
    Object->SamplerType = SAMPLERTYPE_LinearColor;
    auto* UV = CastChecked<UMaterialExpressionConstant2Vector>(
        UMaterialEditingLibrary::CreateMaterialExpression(Material.Get(), UMaterialExpressionConstant2Vector::StaticClass()));
    UV->R = UV->G = 0.5f;
    auto* Call = CastChecked<UMaterialExpressionMaterialFunctionCall>(
        UMaterialEditingLibrary::CreateMaterialExpression(Material.Get(), UMaterialExpressionMaterialFunctionCall::StaticClass()));
    Call->SetMaterialFunction(Function);
    Call->FunctionInputs[0].Input.Connect(0, Object);
    Call->FunctionInputs[1].Input.Connect(0, UV);
    Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Call);
    TestTrue(TEXT("Texture consumer compiles"), CollectAssetCompileDiagnostics(Material.Get(), Material->GetPathName(), false).bOk);
    VerifyPreviewColor(*this, Material.Get(), FLinearColor(0.2f, 0.4f, 0.6f));
    auto* Alpha = CastChecked<UMaterialExpressionComponentMask>(
        UMaterialEditingLibrary::CreateMaterialExpression(Material.Get(), UMaterialExpressionComponentMask::StaticClass()));
    Alpha->R = Alpha->G = Alpha->B = false;
    Alpha->A = true;
    Alpha->Input.Connect(0, Call);
    Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Alpha);
    TestTrue(TEXT("Alpha consumer compiles"), CollectAssetCompileDiagnostics(Material.Get(), Material->GetPathName(), false).bOk);
    VerifyPreviewPixels(*this, Material.Get(), 64.0f / 255.0f);
    return true;
}

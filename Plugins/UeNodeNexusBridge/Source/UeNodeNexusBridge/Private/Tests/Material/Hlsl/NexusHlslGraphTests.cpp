#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Diagnostics/Compilation/UeNodeNexusBridgeCompilation.h"
#include "Tests/Material/Preview/NexusPreviewRender.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusHlslGraph,
    "Nexus.Hlsl.GeneratedFunctionGpu",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FNexusHlslGraph::RunTest(const FString& Parameters)
{
    using namespace UeNodeNexusBridge;
    FString Asset;
    if (!FParse::Value(FCommandLine::Get(), TEXT("NexusHlslAsset="), Asset))
    {
        AddInfo(TEXT("Specify NexusHlslAsset to verify a generated material function"));
        return true;
    }
    auto* Function = LoadObject<UMaterialFunction>(nullptr, *Asset);
    if (!TestNotNull(TEXT("Load generated function from disk"), Function))
    {
        return false;
    }
    int32 InputCount = 0, OutputCount = 0;
    for (UMaterialExpression* Expression : Function->GetExpressions())
    {
        TestFalse(TEXT("Generated function contains editable native nodes"), Expression->IsA<UMaterialExpressionCustom>());
        InputCount += Expression->IsA<UMaterialExpressionFunctionInput>();
        OutputCount += Expression->IsA<UMaterialExpressionFunctionOutput>();
    }
    TestEqual(TEXT("One public scalar input"), InputCount, 1);
    TestEqual(TEXT("Return value and named out parameter"), OutputCount, 2);
    TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>());
    Material->SetShadingModel(MSM_Unlit);
    auto* Call = CastChecked<UMaterialExpressionMaterialFunctionCall>(
        UMaterialEditingLibrary::CreateMaterialExpression(Material.Get(), UMaterialExpressionMaterialFunctionCall::StaticClass()));
    Call->SetMaterialFunction(Function);
    auto* Input = CastChecked<UMaterialExpressionConstant>(
        UMaterialEditingLibrary::CreateMaterialExpression(Material.Get(), UMaterialExpressionConstant::StaticClass()));
    const FGuid CallGuid = Call->MaterialExpressionGuid;
    Call->FunctionInputs[0].Input.Connect(0, Input);
    Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Call);
    for (const float X : {0.0f, 0.2f, 0.5f, -0.5f})
    {
        Input->R = X;
        Input->PostEditChange();
        const auto State = CollectAssetCompileDiagnostics(Material.Get(), Material->GetPathName(), false);
        TestTrue(TEXT("Consumer shader compiles"), State.bOk);
        const float Expected = FMath::Clamp(0.6f * X + (X > 0.25f ? FMath::Sin(X) : FMath::Cos(X)), 0.0f, 1.0f);
        VerifyPreviewPixels(*this, Material.Get(), Expected);
        TestEqual(TEXT("Consumer call identity stays stable"), Call->MaterialExpressionGuid, CallGuid);
        TestTrue(TEXT("Consumer input connection stays intact"), Call->FunctionInputs[0].Input.Expression == Input);
    }
    auto* Numeric = LoadObject<UMaterialFunction>(nullptr, TEXT("/Game/Hlsl/MF_Numeric.MF_Numeric"));
    if (!TestNotNull(TEXT("Numeric oracle function exists"), Numeric))
    {
        return false;
    }
    Call->SetMaterialFunction(Numeric);
    Call->FunctionInputs[0].Input.Connect(0, Input);
    for (const float X : {0.2f, 0.5f, -0.5f})
    {
        Input->R = X;
        Input->PostEditChange();
        TestTrue(TEXT("Numeric oracle shader compiles"), CollectAssetCompileDiagnostics(Material.Get(), Material->GetPathName(), false).bOk);
        const float Expected = (FMath::Sin(X) + FMath::Cos(X) * 0.2f + FMath::Sqrt(1.e-9f) * 1000.0f
            + 0.7f * 0.3f + 0.2f * 0.1f + FMath::Fmod(-0.7f, 0.2f) * 0.2f + 1.0f) * 0.25f;
        VerifyPreviewPixels(*this, Material.Get(), Expected);
    }
    auto* Uniform = LoadObject<UMaterialFunction>(nullptr, TEXT("/Game/Hlsl/MF_Uniform.MF_Uniform"));
    if (!TestNotNull(TEXT("Uniform arithmetic oracle function exists"), Uniform))
    {
        return false;
    }
    auto* Parameter = CastChecked<UMaterialExpressionScalarParameter>(
        UMaterialEditingLibrary::CreateMaterialExpression(Material.Get(), UMaterialExpressionScalarParameter::StaticClass()));
    Parameter->ParameterName = TEXT("Probe");
    Call->SetMaterialFunction(Uniform);
    Call->FunctionInputs[0].Input.Connect(0, Parameter);
    const float Inputs[] = {0.5f, 1.5f, 2.5f};
    const float Expected[] = {0.1f, 0.3f, 0.3f};
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Inputs); ++Index)
    {
        Parameter->DefaultValue = Inputs[Index];
        Parameter->PostEditChange();
        TestTrue(TEXT("Uniform arithmetic shader compiles"), CollectAssetCompileDiagnostics(Material.Get(), Material->GetPathName(), false).bOk);
        VerifyPreviewPixels(*this, Material.Get(), Expected[Index]);
    }
    return true;
}

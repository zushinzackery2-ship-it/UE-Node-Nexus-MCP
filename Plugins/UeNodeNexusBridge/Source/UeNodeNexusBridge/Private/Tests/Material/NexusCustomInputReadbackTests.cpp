#include "Misc/AutomationTest.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusCustomInputReadback, "Nexus.Material.CustomInputReadback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusCustomInputReadback::RunTest(const FString& Parameters)
{
    FString Asset;
    if (!FParse::Value(FCommandLine::Get(), TEXT("NexusCustomInputAsset="), Asset))
    {
        return true;
    }
    UMaterial* Material = LoadObject<UMaterial>(nullptr, *Asset);
    if (!TestNotNull(TEXT("Saved consumer material"), Material))
    {
        return false;
    }
    UMaterialExpressionCustom* Custom = nullptr;
    for (UMaterialExpression* Expression : Material->GetExpressions())
    {
        if (auto* Found = Cast<UMaterialExpressionCustom>(Expression))
        {
            Custom = Found;
            break;
        }
    }
    if (!TestNotNull(TEXT("Custom expression"), Custom))
    {
        return false;
    }
    TestEqual(TEXT("Three declared inputs"), Custom->Inputs.Num(), 3);
    TSet<FName> SeenNames;
    for (const FCustomInput& Declared : Custom->Inputs)
    {
        TestFalse(TEXT("Input names are unique"), SeenNames.Contains(Declared.InputName));
        SeenNames.Add(Declared.InputName);
        const FExpressionInput& Input = Declared.Input;
        if (!TestNotNull(*Declared.InputName.ToString(), Input.Expression))
        {
            continue;
        }
        const TArray<FExpressionOutput>& Outputs = Input.Expression->GetOutputs();
        if (!TestTrue(TEXT("Selected native output exists"), Outputs.IsValidIndex(Input.OutputIndex)))
        {
            continue;
        }
        const FExpressionOutput& Output = Outputs[Input.OutputIndex];
        TestEqual(TEXT("Source-derived Mask"), Input.Mask, Output.Mask);
        TestEqual(TEXT("Source-derived MaskR"), Input.MaskR, Output.MaskR);
        TestEqual(TEXT("Source-derived MaskG"), Input.MaskG, Output.MaskG);
        TestEqual(TEXT("Source-derived MaskB"), Input.MaskB, Output.MaskB);
        TestEqual(TEXT("Source-derived MaskA"), Input.MaskA, Output.MaskA);
        if (Declared.InputName == TEXT("Position"))
        {
            TestTrue(TEXT("WorldPosition source"), Input.Expression->IsA<UMaterialExpressionWorldPosition>());
            TestEqual(TEXT("WorldPosition XYZ output"), Output.OutputName.ToString(), FString(TEXT("XYZ")));
        }
        else if (Declared.InputName == TEXT("Color"))
        {
            TestTrue(TEXT("Vector parameter source"), Input.Expression->IsA<UMaterialExpressionVectorParameter>());
            TestEqual(TEXT("Vector RGBA output"), Output.OutputName.ToString(), FString(TEXT("RGBA")));
        }
        else if (Declared.InputName == TEXT("Function"))
        {
            TestTrue(TEXT("Function-call source"), Input.Expression->IsA<UMaterialExpressionMaterialFunctionCall>());
            TestTrue(TEXT("Nonfirst function output"), Input.OutputIndex > 0);
            TestEqual(TEXT("Named function output"), Output.OutputName.ToString(), FString(TEXT("Second")));
        }
        else
        {
            AddError(TEXT("Unexpected Custom input name"));
        }
    }
    return !HasAnyErrors();
}

#endif

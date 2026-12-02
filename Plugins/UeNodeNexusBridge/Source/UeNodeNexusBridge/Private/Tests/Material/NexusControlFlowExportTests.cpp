#include "Misc/AutomationTest.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Material/Creation/NexusMaterialExpressionCreate.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionIfThenElse.h"
#include "Materials/MaterialExpressionOperator.h"
#include "Transcode/UeNodeNexusBridgeTranscode.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusControlFlowExportTest,
    "Nexus.Material.ConditionalValueLinks",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusControlFlowExportTest::RunTest(const FString& Parameters)
{
    using namespace UeNodeNexusBridge;
    using namespace UeNodeNexusBridge::Transcode;
    UMaterial* Material = NewObject<UMaterial>(GetTransientPackage());
    auto* Branch = CastChecked<UMaterialExpressionIfThenElse>(CreateNexusMaterialExpression(
        Material, UMaterialExpressionIfThenElse::StaticClass(), 200, 0));
    auto* Condition = CastChecked<UMaterialExpressionOperator>(CreateNexusMaterialExpression(
        Material, UMaterialExpressionOperator::StaticClass(), 0, 0));
    Condition->Operator = EMaterialExpressionOperatorKind::GreaterThan;
    auto* TrueValue = CreateNexusMaterialExpression(Material, UMaterialExpressionConstant::StaticClass(), 0, 200);
    auto* FalseValue = CreateNexusMaterialExpression(Material, UMaterialExpressionConstant::StaticClass(), 0, 400);
    Branch->Condition.Connect(0, Condition);
    Branch->True.Connect(0, TrueValue);
    Branch->False.Connect(0, FalseValue);

    const auto Graph = BuildMaterialRaw(Material)->GetObjectField(TEXT("graph"));
    const auto Expressions = Material->GetExpressions();
    const FString BranchId = MaterialExpressionKey(Branch, Expressions);
    const auto& Links = Graph->GetArrayField(TEXT("links"));
    if (!TestEqual(TEXT("Three conditional input links"), Links.Num(), 3))
    {
        return false;
    }
    UMaterialExpression* Sources[] = {Condition, TrueValue, FalseValue};
    for (const auto& LinkValue : Links)
    {
        const auto Link = LinkValue->AsObject();
        const int32 Input = Link->GetIntegerField(TEXT("to_in"));
        if (!TestTrue(TEXT("Valid conditional input index"), Input >= 0 && Input < 3 && Sources[Input] != nullptr))
        {
            return false;
        }
        TestEqual(TEXT("Conditional link target"), Link->GetStringField(TEXT("to")), BranchId);
        TestEqual(TEXT("Conditional link source"), Link->GetStringField(TEXT("from")), MaterialExpressionKey(Sources[Input], Expressions));
        Sources[Input] = nullptr;
    }
    for (const auto& Item : Graph->GetArrayField(TEXT("nodes")))
    {
        const auto Node = Item->AsObject();
        if (Node->GetStringField(TEXT("guid")) != BranchId)
        {
            continue;
        }
        const auto& Inputs = Node->GetArrayField(TEXT("inputs"));
        if (!TestEqual(TEXT("Conditional input count"), Inputs.Num(), 3))
        {
            return false;
        }
        TestEqual(TEXT("First pin"), Inputs[0]->AsString(), FString(TEXT("Condition")));
        TestEqual(TEXT("Second pin"), Inputs[1]->AsString(), FString(TEXT("True")));
        TestEqual(TEXT("Third pin"), Inputs[2]->AsString(), FString(TEXT("False")));
        return TestEqual(TEXT("Conditional output count"), Node->GetArrayField(TEXT("outputs")).Num(), 1);
    }
    AddError(TEXT("Export omitted the conditional expression"));
    return false;
}

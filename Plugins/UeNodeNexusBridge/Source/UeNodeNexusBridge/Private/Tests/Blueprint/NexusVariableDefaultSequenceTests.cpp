#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/ActorComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Serialization/JsonSerializer.h"
#include "Transcode/Blueprint/Apply/NexusBlueprintVariableDefaults.h"
#include "UeNodeNexusBridgeTranscode.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusVariableDefaultSequence,
    "Nexus.Issues29.Blueprint.DefaultSequence",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusVariableDefaultSequence::RunTest(const FString& Parameters)
{
    using namespace UeNodeNexusBridge::Transcode;
    auto* Blueprint = FKismetEditorUtilities::CreateBlueprint(UActorComponent::StaticClass(), GetTransientPackage(),
        MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("NexusDefaultSequence")),
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    TStrongObjectPtr<UBlueprint> Owner(Blueprint);
    const auto Apply = [Blueprint](const FString& Text, FApplyContext& Context)
    {
        TArray<TSharedPtr<FJsonValue>> Plan;
        check(FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Plan));
        ApplyBlueprintPlan(Blueprint, Plan, Context);
    };
    FApplyContext Context;
    Apply(TEXT(R"NEXUS([
        {"op":"bp_variable_add","name":"CurrentState","type":{"category":"int"},"default":"1"},
        {"op":"bp_default_set","name":"CurrentState","value":"41"},
        {"op":"bp_variable_set","name":"CurrentState","type":{"category":"struct","subobject":"/Script/CoreUObject.Vector"},
         "default":"(X=0.000000000123456789,Y=1.123456789012345,Z=-0.000000000234567891)"},
        {"op":"bp_variable_rename","old":"CurrentState","new":"Offset"},
        {"op":"bp_variable_add","name":"Temporary","type":{"category":"int"},"default":"8"},
        {"op":"bp_variable_remove","name":"Temporary"}
    ])NEXUS"), Context);
    if (!TestEqual(TEXT("default sequence applies"), Context.Failures.Num(), 0))
    {
        for (const auto& Failure : Context.Failures)
        {
            AddError(Failure.Message);
        }
        return false;
    }
    TestEqual(TEXT("only the final member default remains"), Context.BlueprintDefaults.Num(), 1);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
    FinishBlueprintDefaults(Blueprint, Context);
    TestEqual(TEXT("old types and deleted names are not replayed"), Context.Failures.Num(), 0);
    auto* Offset = FindFProperty<FStructProperty>(Blueprint->GeneratedClass, TEXT("Offset"));
    if (!TestNotNull(TEXT("renamed vector member"), Offset))
    {
        return false;
    }
    const FVector Expected(0.000000000123456789, 1.123456789012345, -0.000000000234567891);
    TestTrue(TEXT("renamed default preserves its precise final value"),
        Offset->ContainerPtrToValuePtr<FVector>(Blueprint->GeneratedClass->GetDefaultObject())->Equals(Expected, 0));

    FApplyContext Refused;
    Refused.bCompile = false;
    Apply(TEXT(R"NEXUS([
        {"op":"bp_variable_add","name":"Later","type":{"category":"int"},"default":""},
        {"op":"bp_default_set","name":"Later","value":"3"}
    ])NEXUS"), Refused);
    TestEqual(TEXT("a new nonempty default explicitly requires compilation"), Refused.Failures.Num(), 1);
    TestTrue(TEXT("refusal explains the required flag"), Refused.Failures.Num() == 1
        && Refused.Failures[0].Message.Contains(TEXT("compile=true")));
    FApplyContext Immediate;
    Immediate.bCompile = false;
    Apply(TEXT(R"NEXUS([
        {"op":"bp_default_set","name":"Offset","value":"(X=0.000000000333333333,Y=2.123456789012345,Z=0.000000000444444444)"}
    ])NEXUS"), Immediate);
    FinishBlueprintDefaults(Blueprint, Immediate);
    TestEqual(TEXT("existing typed default works with compile=false"), Immediate.Failures.Num(), 0);
    // A later independent compile has no apply context. It must inherit the
    // exact CDO value rather than consume a rounded transient seed.
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
    Offset = FindFProperty<FStructProperty>(Blueprint->GeneratedClass, TEXT("Offset"));
    const FVector Updated(0.000000000333333333, 2.123456789012345, 0.000000000444444444);
    TestTrue(TEXT("independent later compile preserves the exact existing default"), Offset
        && Offset->ContainerPtrToValuePtr<FVector>(Blueprint->GeneratedClass->GetDefaultObject())->Equals(Updated, 0));
    return !HasAnyErrors();
}
#endif

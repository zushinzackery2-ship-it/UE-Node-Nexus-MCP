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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusVariableDefaults,
    "Nexus.Issues29.Blueprint.VariableDefaults",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusVariableDefaults::RunTest(const FString& Parameters)
{
    using namespace UeNodeNexusBridge::Transcode;
    auto* Blueprint = FKismetEditorUtilities::CreateBlueprint(UActorComponent::StaticClass(), GetTransientPackage(),
        MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("NexusVariableDefaults")),
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    TStrongObjectPtr<UBlueprint> Owner(Blueprint);
    FApplyContext Context;
    const auto Apply = [Blueprint, &Context](const FString& Text)
    {
        TArray<TSharedPtr<FJsonValue>> Plan;
        check(FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Plan));
        ApplyBlueprintPlan(Blueprint, Plan, Context);
    };
    const auto Compile = [Blueprint, &Context]
    {
        FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
        FinishBlueprintDefaults(Blueprint, Context);
    };
    Apply(TEXT(R"NEXUS([
        {"op":"bp_variable_add","name":"CurrentState","type":{"category":"int"},"default":"41",
         "category":"","tooltip":"","flags":[],"rep_notify":""}
    ])NEXUS"));
    if (!TestEqual(TEXT("full declaration accepts its default"), Context.Failures.Num(), 0)
        || !TestEqual(TEXT("full declaration queues one precise default"), Context.BlueprintDefaults.Num(), 1))
    {
        return false;
    }
    TestEqual(TEXT("metadata regeneration preserves the queued default"), Context.BlueprintDefaults[0].Value, FString(TEXT("41")));
    Apply(TEXT(R"NEXUS([
        {"op":"bp_default_set","name":"CurrentState","value":"41"},
        {"op":"bp_variable_add","name":"Offset","type":{"category":"struct","subobject":"/Script/CoreUObject.Vector"},
         "default":"(X=0.000000000123456789,Y=1.123456789012345,Z=-0.000000000234567891)",
         "category":"","tooltip":"","flags":[],"rep_notify":""},
        {"op":"bp_default_set","name":"bAutoActivate","value":"true"}
    ])NEXUS"));
    if (!TestEqual(TEXT("split declaration and default are accepted before full compilation"), Context.Failures.Num(), 0))
    {
        for (const auto& Failure : Context.Failures)
        {
            AddError(Failure.Message);
        }
        return false;
    }
    Compile();
    TestTrue(TEXT("complete Blueprint compiled"), Blueprint->Status != BS_Error);
    auto* Cdo = Blueprint->GeneratedClass->GetDefaultObject();
    auto* State = FindFProperty<FIntProperty>(Blueprint->GeneratedClass, TEXT("CurrentState"));
    auto* Offset = FindFProperty<FStructProperty>(Blueprint->GeneratedClass, TEXT("Offset"));
    auto* Active = FindFProperty<FBoolProperty>(Blueprint->GeneratedClass, TEXT("bAutoActivate"));
    if (!TestNotNull(TEXT("new integer property"), State) || !TestNotNull(TEXT("new vector property"), Offset)
        || !TestNotNull(TEXT("inherited native property"), Active))
    {
        return false;
    }
    TestEqual(TEXT("new member default reaches the real CDO"), State->GetPropertyValue_InContainer(Cdo), 41);
    TestTrue(TEXT("inherited default reaches the real CDO"), Active->GetPropertyValue_InContainer(Cdo));
    const FVector Expected(0.000000000123456789, 1.123456789012345, -0.000000000234567891);
    TestTrue(TEXT("vector default preserves authored precision"), Offset->ContainerPtrToValuePtr<FVector>(Cdo)->Equals(Expected, 0));
    TStrongObjectPtr<UObject> Instance(NewObject<UObject>(GetTransientPackage(), Blueprint->GeneratedClass));
    TestTrue(TEXT("new instances inherit the precise CDO"), Offset->ContainerPtrToValuePtr<FVector>(Instance.Get())->Equals(Expected, 0));

    Apply(TEXT(R"NEXUS([
        {"op":"bp_default_set","name":"Offset","value":"(X=2)"},
        {"op":"bp_default_set","name":"Offset","value":"(Y=0.000000000555555555)"}
    ])NEXUS"));
    Compile();
    Cdo = Blueprint->GeneratedClass->GetDefaultObject();
    State = FindFProperty<FIntProperty>(Blueprint->GeneratedClass, TEXT("CurrentState"));
    Offset = FindFProperty<FStructProperty>(Blueprint->GeneratedClass, TEXT("Offset"));
    const FVector Partial(2, 0.000000000555555555, Expected.Z);
    TestTrue(TEXT("partial writes retain untouched and previously projected precise members"),
        Offset && Offset->ContainerPtrToValuePtr<FVector>(Cdo)->Equals(Partial, 0));

    FString Error;
    TestFalse(TEXT("invalid defaults fail during property import"), StageBlueprintDefault(Blueprint, TEXT("CurrentState"), TEXT("invalid"), Error));
    TestEqual(TEXT("rejected default leaves the CDO intact"), State->GetPropertyValue_InContainer(Cdo), 41);
    Error.Reset();
    TestTrue(TEXT("empty own default clears the value"), StageBlueprintDefault(Blueprint, TEXT("CurrentState"), TEXT(""), Error));
    TestEqual(TEXT("empty default clears the compiled CDO"), State->GetPropertyValue_InContainer(Cdo), 0);
    TestFalse(TEXT("unknown fields still fail"), StageBlueprintDefault(Blueprint, TEXT("UnknownField"), TEXT("1"), Error));

    Apply(TEXT(R"NEXUS([
        {"op":"bp_variable_set","name":"CurrentState","type":{"category":"string"},"default":"hello"}
    ])NEXUS"));
    TestEqual(TEXT("type change validates against the new skeleton"), Context.Failures.Num(), 0);
    Compile();
    auto* Text = FindFProperty<FStrProperty>(Blueprint->GeneratedClass, TEXT("CurrentState"));
    if (!TestNotNull(TEXT("changed string property"), Text))
    {
        return false;
    }
    TestEqual(TEXT("changed type keeps its own default syntax"), Text->GetPropertyValue_InContainer(Blueprint->GeneratedClass->GetDefaultObject()), FString(TEXT("hello")));
    return !HasAnyErrors();
}
#endif

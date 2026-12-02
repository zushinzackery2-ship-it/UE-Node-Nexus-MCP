#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/ActorComponent.h"
#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "K2Node_CallFunction.h"
#include "K2Node_FunctionEntry.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNexusMemberCallOracle,
    "Nexus.Issues29.Blueprint.ColdMemberCall",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNexusMemberCallOracle::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
    FString File;
    if (FParse::Value(FCommandLine::Get(), TEXT("NexusStressOracle="), File))
    {
        Names.Add(TEXT("SavedCandidate"));
        Commands.Add(File);
    }
}

bool FNexusMemberCallOracle::RunTest(const FString& Parameters)
{
    FString Text;
    TSharedPtr<FJsonObject> Oracle;
    if (!FFileHelper::LoadFileToString(Text, *Parameters)
        || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Oracle))
    {
        AddError(TEXT("member call oracle file could not be read"));
        return false;
    }
    auto* Provider = LoadObject<UBlueprint>(nullptr, *Oracle->GetStringField(TEXT("provider")));
    auto* Caller = LoadObject<UBlueprint>(nullptr, *Oracle->GetStringField(TEXT("caller")));
    auto* Data = LoadObject<UObject>(nullptr, *Oracle->GetStringField(TEXT("data_asset")));
    if (!TestNotNull(TEXT("saved provider"), Provider) || !TestNotNull(TEXT("saved caller"), Caller)
        || !TestNotNull(TEXT("saved data asset"), Data))
    {
        return false;
    }
    if (!TestNotNull(TEXT("provider generated class"), Provider->GeneratedClass.Get())
        || !TestNotNull(TEXT("caller generated class"), Caller->GeneratedClass.Get()))
    {
        return false;
    }
    TestTrue(TEXT("cold provider and caller compiled"), Provider->Status != BS_Error && Caller->Status != BS_Error);
    TestEqual(TEXT("short name resolved the expected DataAsset class"), Data->GetClass()->GetPathName(),
        Oracle->GetStringField(TEXT("expected_data_class")));
    TestTrue(TEXT("provider is an actual ActorComponent class"), Provider->GeneratedClass->IsChildOf(UActorComponent::StaticClass()));
    UFunction* Query = Provider->GeneratedClass->FindFunctionByName(TEXT("GetState"));
    UFunction* Exercise = Caller->GeneratedClass->FindFunctionByName(TEXT("Exercise"));
    if (!TestNotNull(TEXT("native pure member function"), Query) || !TestNotNull(TEXT("native caller function"), Exercise))
    {
        return false;
    }
    TestTrue(TEXT("member function keeps Pure/Public flags"), Query->HasAllFunctionFlags(FUNC_BlueprintPure | FUNC_Public));
    TestFalse(TEXT("member function is not static"), Query->HasAnyFunctionFlags(FUNC_Static));
    auto* Input = FindFProperty<FObjectPropertyBase>(Exercise, TEXT("Cycle"));
    auto* Result = FindFProperty<FIntProperty>(Exercise, TEXT("Result"));
    auto* Marker = FindFProperty<FIntProperty>(Data->GetClass(), TEXT("Marker"));
    auto* State = FindFProperty<FIntProperty>(Provider->GeneratedClass, TEXT("CurrentState"));
    if (!TestNotNull(TEXT("native object input"), Input) || !TestNotNull(TEXT("native integer result"), Result)
        || !TestNotNull(TEXT("native DataAsset marker"), Marker)
        || !TestNotNull(TEXT("native component state"), State))
    {
        return false;
    }
    TStrongObjectPtr<UObject> Target(NewObject<UObject>(GetTransientPackage(), Provider->GeneratedClass));
    TestEqual(TEXT("saved component default survives cold load"), State->GetPropertyValue_InContainer(Target.Get()),
        Oracle->GetIntegerField(TEXT("expected_state")));
    FStructOnScope Arguments(Exercise);
    Input->SetObjectPropertyValue_InContainer(Arguments.GetStructMemory(), Target.Get());
    Caller->GeneratedClass->GetDefaultObject()->ProcessEvent(Exercise, Arguments.GetStructMemory());
    TestEqual(TEXT("saved external member call executes"), Result->GetPropertyValue_InContainer(Arguments.GetStructMemory()),
        Oracle->GetIntegerField(TEXT("expected_state")));
    TestEqual(TEXT("short-name DataAsset value survives cold load"), Marker->GetPropertyValue_InContainer(Data),
        Oracle->GetIntegerField(TEXT("expected_marker")));
    State->SetPropertyValue_InContainer(Target.Get(), Oracle->GetIntegerField(TEXT("expected_mutated_state")));
    Caller->GeneratedClass->GetDefaultObject()->ProcessEvent(Exercise, Arguments.GetStructMemory());
    TestEqual(TEXT("caller reads the linked component instance"), Result->GetPropertyValue_InContainer(Arguments.GetStructMemory()),
        Oracle->GetIntegerField(TEXT("expected_mutated_state")));
    int32 WiredCalls = 0;
    for (UEdGraph* Graph : Caller->FunctionGraphs)
    {
        if (Graph->GetFName() != Exercise->GetFName())
        {
            continue;
        }
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            const auto* Call = Cast<UK2Node_CallFunction>(Node);
            const auto* Function = Call ? Call->GetTargetFunction() : nullptr;
            const auto* Self = Call ? Call->FindPin(TEXT("self")) : nullptr;
            const UClass* Owner = Function ? Function->GetOwnerClass() : nullptr;
            // Editor references may resolve the skeleton's UFunction. Compare
            // the authoritative declaration rather than its temporary address.
            if (Call)
            {
                AddInfo(FString::Printf(TEXT("cold member target=%s authoritative_owner=%s self_links=%d"),
                    *GetPathNameSafe(Function), *GetPathNameSafe(Owner ? Owner->GetAuthoritativeClass() : nullptr),
                    Self ? Self->LinkedTo.Num() : 0));
            }
            if (Function && Owner && Function->GetFName() == Query->GetFName()
                && Owner->GetAuthoritativeClass() == Provider->GeneratedClass->GetAuthoritativeClass()
                && Self && Self->LinkedTo.Num() == 1
                && Self->LinkedTo[0]->PinName == TEXT("Cycle")
                && Cast<UK2Node_FunctionEntry>(Self->LinkedTo[0]->GetOwningNode()))
            {
                ++WiredCalls;
            }
        }
    }
    TestEqual(TEXT("cold graph keeps the linked target pin"), WiredCalls, 1);
    return !HasAnyErrors();
}
#endif

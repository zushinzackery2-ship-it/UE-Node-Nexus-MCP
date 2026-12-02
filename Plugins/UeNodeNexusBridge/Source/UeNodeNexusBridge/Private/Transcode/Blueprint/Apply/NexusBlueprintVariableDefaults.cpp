#include "NexusBlueprintVariableDefaults.h"
#include "UeNodeNexusBridgeTranscodeApi.h"

#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UnrealType.h"

namespace UeNodeNexusBridge::Transcode
{
static bool WriteDefault(UObject* Cdo, const FString& Name, const FString& Value, FString& Error)
{
    FProperty* Property = Cdo ? Cdo->GetClass()->FindPropertyByName(FName(*Name)) : nullptr;
    if (!Value.IsEmpty() || !Property || !IsEditableProperty(Property) || IsDerivedProperty(Cdo->GetClass(), Property))
    {
        return ImportPropertyValue(Cdo, Name, Value, Error, false);
    }
    Cdo->Modify();
    Property->ClearValue_InContainer(Cdo);
    return true;
}

bool StageBlueprintDefault(UBlueprint* Blueprint, const FString& Name, const FString& Value, FString& Error, bool bCompile)
{
    auto* Variable = Blueprint->NewVariables.FindByPredicate([&Name](const FBPVariableDescription& Item)
    {
        return Item.VarName == FName(*Name);
    });
    UObject* Cdo = Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr;
    if (!Variable)
    {
        return WriteDefault(Cdo, Name, Value, Error);
    }
    UObject* SkeletonCdo = Blueprint->SkeletonGeneratedClass ? Blueprint->SkeletonGeneratedClass->GetDefaultObject() : nullptr;
    FProperty* Property = SkeletonCdo ? SkeletonCdo->GetClass()->FindPropertyByName(Variable->VarName) : nullptr;
    if (!Property)
    {
        Error = TEXT("Blueprint skeleton does not declare variable ") + Name;
        return false;
    }
    FProperty* CompiledProperty = Cdo ? Cdo->GetClass()->FindPropertyByName(Variable->VarName) : nullptr;
    const bool bCurrentType = CompiledProperty && CompiledProperty->SameType(Property);
    if (!bCompile && !bCurrentType)
    {
        if (!Value.IsEmpty())
        {
            Error = TEXT("compile=true is required to write a default for a new or changed variable type: ") + Name;
            return false;
        }
        Variable->DefaultValue.Reset();
        return true;
    }
    // Member edits regenerate the skeleton before the full class. Validate with
    // its current type, then let UE encode the seed consumed by compilation.
    if (bCurrentType)
    {
        // Partial struct text must start with the current CDO, whose untouched
        // members may be more precise than the skeleton's compiled seed.
        Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(SkeletonCdo),
            CompiledProperty->ContainerPtrToValuePtr<void>(Cdo));
    }
    if (!WriteDefault(SkeletonCdo, Name, Value, Error))
    {
        return false;
    }
    FString Seed;
    if (!FBlueprintEditorUtils::PropertyValueToString(Property, reinterpret_cast<const uint8*>(SkeletonCdo), Seed, SkeletonCdo))
    {
        Error = TEXT("cannot encode Blueprint default for ") + Name;
        return false;
    }
    if (bCurrentType && !WriteDefault(Cdo, Name, Value, Error))
    {
        return false;
    }
    Blueprint->Modify();
    // Without compilation the existing CDO is authoritative on a later compile;
    // a rounded seed must not override the exact value already imported there.
    Variable->DefaultValue = bCompile ? Seed : FString();
    return true;
}

FString BlueprintDefaultText(UBlueprint* Blueprint, const FName Name)
{
    const bool bLocal = Blueprint->NewVariables.ContainsByPredicate([Name](const FBPVariableDescription& Item) { return Item.VarName == Name; });
    UClass* Class = bLocal ? Blueprint->SkeletonGeneratedClass : Blueprint->GeneratedClass;
    UObject* Cdo = Class ? Class->GetDefaultObject() : nullptr;
    FProperty* Property = Class ? Class->FindPropertyByName(Name) : nullptr;
    return Property && Cdo ? ExportPropertyValue(Cdo, Property) : FString();
}

void FinishBlueprintDefaults(UBlueprint* Blueprint, FApplyContext& Context)
{
    if (!Blueprint || Context.BlueprintDefaults.IsEmpty() || !Context.Failures.IsEmpty())
    {
        return;
    }
    auto* Class = Cast<UBlueprintGeneratedClass>(Blueprint->GeneratedClass);
    if (!Class)
    {
        Context.Fail(INDEX_NONE, TEXT("member_failed"), TEXT("Blueprint has no generated Blueprint class after compilation"));
        return;
    }
    UObject* Cdo = Class->GetDefaultObject();
    for (const FBlueprintDefaultWrite& Write : Context.BlueprintDefaults)
    {
        FString Error;
        // UE's vector seed format rounds to six decimals. The authored property
        // text is the authority after the complete graph has compiled.
        if (!WriteDefault(Cdo, Write.Name, Write.Value, Error))
        {
            Context.Fail(Write.Index, TEXT("member_failed"), Error);
        }
    }
    if (Context.Failures.IsEmpty())
    {
        Class->UpdateCustomPropertyListForPostConstruction();
        Context.BlueprintDefaults.Reset();
    }
}
}

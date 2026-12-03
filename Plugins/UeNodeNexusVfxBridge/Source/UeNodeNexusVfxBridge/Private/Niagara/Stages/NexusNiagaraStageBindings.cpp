#include "NexusNiagaraStages.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraEmitter.h"
#include "NiagaraParameterBinding.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "Binding/NexusNiagaraInputBinding.h"
#include "Values/NexusNiagaraValue.h"
#include "UObject/UnrealType.h"

namespace UeNodeNexusBridge::VfxTranscode
{
bool StageBindingText(FProperty& Property, UNiagaraSimulationStageBase& Stage, FString& Text)
{
    const auto* Struct = CastField<FStructProperty>(&Property);
    if (!Struct)
    {
        return false;
    }
    if (Struct->Struct == FNiagaraParameterBindingWithValue::StaticStruct())
    {
        const auto& Binding = *Struct->ContainerPtrToValuePtr<FNiagaraParameterBindingWithValue>(&Stage);
        Text = Binding.AliasedParameter.GetName().IsNone() ? FString::FromInt(Binding.GetDefaultValue<int32>())
            : TEXT("@link(") + Binding.AliasedParameter.GetName().ToString() + TEXT(")");
        return true;
    }
    if (Struct->Struct == FNiagaraVariableAttributeBinding::StaticStruct())
    {
        Text = Struct->ContainerPtrToValuePtr<FNiagaraVariableAttributeBinding>(&Stage)->GetName().ToString();
        return true;
    }
    if (Struct->Struct == FNiagaraVariableDataInterfaceBinding::StaticStruct())
    {
        Text = Struct->ContainerPtrToValuePtr<FNiagaraVariableDataInterfaceBinding>(&Stage)->BoundVariable.GetName().ToString();
        return true;
    }
    return false;
}

bool SetStageBinding(FProperty& Property, UNiagaraSimulationStageBase& Stage, FNiagaraEmitterHandle& Handle,
    const FString& Value, FString& Error)
{
    auto* Struct = CastField<FStructProperty>(&Property);
    if (!Struct)
    {
        return false;
    }
    if (Struct->Struct == FNiagaraParameterBindingWithValue::StaticStruct())
    {
        auto& Binding = *Struct->ContainerPtrToValuePtr<FNiagaraParameterBindingWithValue>(&Stage);
        if (Value.StartsWith(TEXT("@link(")) && Value.EndsWith(TEXT(")")))
        {
            const FString Name = Value.Mid(6, Value.Len() - 7);
            const bool bAllowed = (Name.StartsWith(TEXT("User.")) && Binding.AllowUserParameters())
                || (Name.StartsWith(TEXT("System.")) && Binding.AllowSystemParameters())
                || (Name.StartsWith(TEXT("Emitter.")) && Binding.AllowEmitterParameters());
            if (!bAllowed || Name.Contains(TEXT(" ")) || Name.EndsWith(TEXT(".")))
            {
                Error = TEXT("stage binding requires a parameter in an allowed User, System or Emitter namespace");
                return false;
            }
            const auto Type = Binding.GetDefaultAliasedParameter().GetType();
            if (Name.StartsWith(TEXT("User.")))
            {
                const auto* System = Stage.GetTypedOuter<UNiagaraSystem>();
                FInputBindingError Failure;
                if (!System || !ValidateUserParameter(System->GetExposedParameters(), Name, Type, Failure))
                {
                    Error = Failure.Message.IsEmpty() ? TEXT("stage binding has no owning Niagara system") : Failure.Message;
                    return false;
                }
            }
            Stage.Modify();
            Binding.AliasedParameter = FNiagaraVariableBase(Type, FName(*Name));
            Binding.ResolvedParameter = Binding.AliasedParameter;
            Binding.OnRenameEmitter(Handle.GetInstance().Emitter->GetUniqueEmitterName());
        }
        else
        {
            FParsedValue Parsed;
            if (!ParseParameterValue(FNiagaraTypeDefinition::GetIntDef(), Value, Parsed, Error) || Parsed.Integer < 0)
            {
                Error = TEXT("stage iteration/dispatch value requires a nonnegative integer or @link(Namespace.Name)");
                return false;
            }
            Stage.Modify();
            Binding.AliasedParameter.SetName(NAME_None);
            Binding.ResolvedParameter.SetName(NAME_None);
            Binding.SetDefaultValueEditorOnly<int32>(Parsed.Integer);
        }
    }
    else if (Struct->Struct == FNiagaraVariableAttributeBinding::StaticStruct())
    {
        Stage.Modify();
        Struct->ContainerPtrToValuePtr<FNiagaraVariableAttributeBinding>(&Stage)->SetValue(FName(*Value),
            Stage.GetOuterEmitterBase(), Property.GetFName() == GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, EnabledBinding)
                ? ENiagaraRendererSourceDataMode::Emitter : ENiagaraRendererSourceDataMode::Particles);
    }
    else if (Struct->Struct == FNiagaraVariableDataInterfaceBinding::StaticStruct())
    {
        Stage.Modify();
        Struct->ContainerPtrToValuePtr<FNiagaraVariableDataInterfaceBinding>(&Stage)->BoundVariable.SetName(FName(*Value));
    }
    else
    {
        return false;
    }
    FPropertyChangedEvent Changed(&Property);
    Stage.PostEditChangeProperty(Changed);
    return true;
}
}

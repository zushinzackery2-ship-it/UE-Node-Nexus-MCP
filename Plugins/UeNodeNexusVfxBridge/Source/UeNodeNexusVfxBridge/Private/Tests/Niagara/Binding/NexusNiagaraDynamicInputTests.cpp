#include "Misc/AutomationTest.h"
#include "Niagara/Modules/Binding/NexusNiagaraDynamicInput.h"
#include "Niagara/Modules/UeNodeNexusBridgeNiagaraModuleStack.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraGraph.h"
#include "NiagaraScriptVariable.h"
#include "EdGraph/EdGraphPin.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusNiagaraDynamicInput,
    "Nexus.Niagara.DynamicInput.IdentityAndDefaults",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusNiagaraDynamicInput::RunTest(const FString& Parameters)
{
    using namespace UeNodeNexusBridge;
    using namespace VfxTranscode;
    auto* Template = LoadObject<UNiagaraEmitter>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Emitters/Minimal.Minimal"));
    auto* Rate = LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/Modules/Emitter/SpawnRate.SpawnRate"));
    if (!TestNotNull(TEXT("template"), Template) || !TestNotNull(TEXT("module"), Rate))
    {
        return false;
    }
    auto* System = NewObject<UNiagaraSystem>();
    UNiagaraSystemFactoryNew::InitializeSystem(System, true);
    FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Template, Template->GetExposedVersion().VersionGuid);
    auto& Emitter = System->GetEmitterHandles()[0];
    auto* Output = NiagaraModuleStack::ResolveOutputNode(&Emitter, TEXT("EmitterUpdateScript"));
    auto* Module = FNiagaraStackGraphUtilities::AddScriptModuleToStack(Rate, *Output);
    auto Tree = MakeShared<FJsonObject>();
    Tree->SetStringField(TEXT("script"), TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeFloat.RandomRangeFloat"));
    auto Inputs = MakeShared<FJsonObject>();
    auto Minimum = MakeShared<FJsonObject>();
    Minimum->SetStringField(TEXT("mode"), TEXT("set"));
    Minimum->SetStringField(TEXT("value"), TEXT("7"));
    Inputs->SetObjectField(TEXT("Minimum"), Minimum);
    Tree->SetObjectField(TEXT("inputs"), Inputs);
    FInputBindingContext Context;
    FInputBindingError Error;
    bool Changed = false;
    if (!TestTrue(TEXT("create random input"), ApplyDynamicInput(*System, Emitter, *Module, TEXT("SpawnRate"), Tree, Context, Changed, Error)))
    {
        AddError(Error.Message);
        return false;
    }
    FNiagaraVariable Variable;
    ResolveModuleInput(*Module, TEXT("SpawnRate"), Variable, Error);
    auto* Parent = Context.Resolve(*System, Emitter, *Module, Variable, Error);
    auto* Dynamic = Parent->GetDynamicInputNode();
    const FGuid Guid = Dynamic->NodeGuid;
    Changed = false;
    TestTrue(TEXT("same expression succeeds"), ApplyDynamicInput(*System, Emitter, *Module, TEXT("SpawnRate"), Tree, Context, Changed, Error));
    TestFalse(TEXT("same expression is a native no-op"), Changed);
    Inputs->RemoveField(TEXT("Minimum"));
    TestTrue(TEXT("omitted override resets"), ApplyDynamicInput(*System, Emitter, *Module, TEXT("SpawnRate"), Tree, Context, Changed, Error));
    Parent = Context.Resolve(*System, Emitter, *Module, Variable, Error);
    TestEqual(TEXT("editing children preserves function identity"), Parent->GetDynamicInputNode()->NodeGuid, Guid);
    FNiagaraVariable ChildVariable;
    ResolveModuleInput(*Dynamic, TEXT("Minimum"), ChildVariable, Error);
    auto* Child = Context.Resolve(*System, Emitter, *Dynamic, ChildVariable, Error);
    TestFalse(TEXT("omitted child is at native default"), Child->CanReset());
    FNiagaraVariable Toggle;
    if (!TestTrue(TEXT("real random range inline switch resolves"), ResolveModuleInput(*Dynamic, TEXT("Override Seed"), Toggle, Error)))
    {
        AddError(Error.Message);
        return false;
    }
    const auto* ToggleMetadata = Dynamic->GetCalledGraph()->GetScriptVariable(Toggle.GetName());
    TestTrue(TEXT("seed switch is an inline condition"), ToggleMetadata->Metadata.bInlineEditConditionToggle);
    auto Enabled = MakeShared<FJsonObject>();
    Enabled->SetStringField(TEXT("mode"), TEXT("set"));
    Enabled->SetStringField(TEXT("value"), TEXT("true"));
    Inputs->SetObjectField(TEXT("Override Seed"), Enabled);
    TestTrue(TEXT("inline child can be enabled"), ApplyDynamicInput(*System, Emitter, *Module, TEXT("SpawnRate"), Tree, Context, Changed, Error));
    Inputs->RemoveField(TEXT("Override Seed"));
    TestTrue(TEXT("omitted inline child returns to default"), ApplyDynamicInput(*System, Emitter, *Module, TEXT("SpawnRate"), Tree, Context, Changed, Error));
    auto* TogglePin = FindModuleOverridePin(*Dynamic, Toggle.GetName());
    if (!TestNotNull(TEXT("inline native pin remains"), TogglePin))
    {
        return false;
    }
    TestEqual(TEXT("inline toggle actually reset"), TogglePin->DefaultValue.ToLower(),
        ToggleMetadata->GetStaticSwitchDefaultValue() ? FString(TEXT("true")) : FString(TEXT("false")));
    Tree->SetStringField(TEXT("script"), TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeInt.RandomRangeInt"));
    Changed = false;
    TestFalse(TEXT("integer script cannot feed float input"), ApplyDynamicInput(*System, Emitter, *Module, TEXT("SpawnRate"), Tree, Context, Changed, Error));
    TestFalse(TEXT("rejected type did not change graph"), Changed);
    Parent = Context.Resolve(*System, Emitter, *Module, Variable, Error);
    TestEqual(TEXT("rejection preserves dynamic function identity"), Parent->GetDynamicInputNode()->NodeGuid, Guid);
    return true;
}

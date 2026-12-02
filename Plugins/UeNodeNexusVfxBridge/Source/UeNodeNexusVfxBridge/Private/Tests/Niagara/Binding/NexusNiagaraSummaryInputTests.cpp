#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Niagara/Modules/Binding/NexusNiagaraInputBinding.h"
#include "Niagara/Modules/UeNodeNexusBridgeNiagaraModuleStack.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterEditorData.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "ViewModels/HierarchyEditor/NiagaraSummaryViewViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/Stack/NiagaraStackEntry.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusNiagaraSummaryInput,
    "Nexus.Niagara.InputOwnership.SummaryView",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNexusNiagaraSummaryInput::RunTest(const FString& Parameters)
{
    using namespace UeNodeNexusBridge;
    using namespace VfxTranscode;
    auto* Template = LoadObject<UNiagaraEmitter>(nullptr,
        TEXT("/Niagara/DefaultAssets/Templates/Emitters/Minimal.Minimal"));
    auto* Script = LoadObject<UNiagaraScript>(nullptr,
        TEXT("/Niagara/Modules/Emitter/SpawnBurst_Instantaneous.SpawnBurst_Instantaneous"));
    if (!TestNotNull(TEXT("template"), Template) || !TestNotNull(TEXT("module script"), Script))
    {
        return false;
    }
    auto* System = NewObject<UNiagaraSystem>();
    TStrongObjectPtr<UNiagaraSystem> Owner(System);
    ON_SCOPE_EXIT
    {
        AddInfo(FString::Printf(TEXT("summary fixture cleanup: active_compilations=%d"), System->HasActiveCompilations()));
        // ViewModel initialization can enqueue compilation even for data-only
        // views. This input fixture owns the transient system and its requests.
        System->KillAllActiveCompilations();
        TestFalse(TEXT("summary fixture leaves no owned compile requests"), System->HasActiveCompilations());
    };
    UNiagaraSystemFactoryNew::InitializeSystem(System, true);
    FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Template, Template->GetExposedVersion().VersionGuid);
    auto& Emitter = System->GetEmitterHandles()[0];
    auto* Output = NiagaraModuleStack::ResolveOutputNode(&Emitter, TEXT("EmitterUpdateScript"));
    auto* Module = FNiagaraStackGraphUtilities::AddScriptModuleToStack(Script, *Output);
    auto* EditorData = CastChecked<UNiagaraEmitterEditorData>(Emitter.GetInstance().GetEmitterData()->GetEditorData());
    EditorData->SetShowSummaryView(true);
    FInputBindingError Error;
    FNiagaraVariable Variable;
    if (!TestTrue(TEXT("typed input resolves"), ResolveModuleInput(*Module, TEXT("Spawn Count"), Variable, Error)))
    {
        AddError(Error.Message);
        return false;
    }
    {
        FNiagaraSystemViewModelOptions Options;
        Options.bCanAutoCompile = false;
        Options.bCanSimulate = false;
        Options.bIsForDataProcessingOnly = true;
        Options.MessageLogGuid = FGuid::NewGuid();
        auto ViewModel = MakeShared<FNiagaraSystemViewModel>();
        ViewModel->Initialize(*System, Options);
        auto* Root = ViewModel->GetEmitterHandleViewModels()[0]->GetEmitterStackViewModel()->GetRootEntry();
        TArray<UNiagaraStackFunctionInput*> Inputs;
        Root->GetUnfilteredChildrenOfType(Inputs, true);
        TestEqual(TEXT("native summary root has no unlisted script inputs"), Inputs.Num(), 0);
    }
    {
        FInputBindingContext Bindings;
        const bool bBeforeLookup = System->GetOutermost()->IsDirty();
        TestNotNull(TEXT("summary presentation still resolves the real script input"),
            Bindings.Resolve(*System, Emitter, *Module, Variable, Error));
        TestEqual(TEXT("lookup preserves package dirty state"), System->GetOutermost()->IsDirty(), bBeforeLookup);
        if (!Error.Code.IsEmpty())
        {
            AddError(Error.Code + TEXT(": ") + Error.Message);
        }
        bool bChanged = false;
        TestTrue(TEXT("summary view accepts a native local write"),
            ApplyNativeInput(*System, Emitter, *Module, TEXT("Spawn Count"), TEXT("7"),
                TEXT("ns_module_input_set"), false, Bindings, bChanged, Error));
        TestTrue(TEXT("native write changed the input"), bChanged);
        auto* Input = Bindings.Resolve(*System, Emitter, *Module, Variable, Error);
        if (Input)
        {
            TestEqual(TEXT("independent native value is seven"),
                *reinterpret_cast<const int32*>(Input->GetLocalValueStruct()->GetStructMemory()), 7);
        }
        TestTrue(TEXT("summary view accepts reset"), ApplyNativeInput(*System, Emitter, *Module,
            TEXT("Spawn Count"), FString(), TEXT("ns_module_input_reset"), false, Bindings, bChanged, Error));
        Bindings.Reset();
        TestTrue(TEXT("summary preference restored before caller can save"), EditorData->ShouldShowSummaryView());
    }
    TestTrue(TEXT("author summary preference restored"), EditorData->ShouldShowSummaryView());
    EditorData->SetShowSummaryView(false);
    auto* SummaryModule = EditorData->GetSummaryRoot()->AddChild<UNiagaraHierarchyModule>();
    SummaryModule->Initialize(*Module);
    FInputBindingContext FullView;
    TestNotNull(TEXT("full view control resolves"), FullView.Resolve(*System, Emitter, *Module, Variable, Error));
    TArray<UNiagaraStackFunctionInput*> Displayed;
    FullView.ResolveRoot(*System, Emitter, Error)->GetUnfilteredChildrenOfType(Displayed, true);
    int32 Count = 0;
    for (auto* Input : Displayed)
    {
        if (&Input->GetInputFunctionCallNode() == Module
            && Input->GetInputParameterHandle().GetParameterHandleString() == Variable.GetName())
        {
            ++Count;
        }
    }
    TestEqual(TEXT("fixture has both summary and script presentations"), Count, 2);
    return true;
}
#endif

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Diagnostics/NexusAssetCompilation.h"
#include "Niagara/Compilation/NexusNiagaraCompilation.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"

using namespace UeNodeNexusBridge;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNexusNiagaraDisabledEmitter,
    "Nexus.Issues29.Niagara.DisabledEmitterCompilationHistory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FNexusNiagaraDisabledEmitter::RunTest(const FString& Parameters)
{
    auto* Template = LoadObject<UNiagaraEmitter>(nullptr,
        TEXT("/Niagara/DefaultAssets/Templates/Emitters/Minimal.Minimal"));
    if (!TestNotNull(TEXT("engine emitter template is available"), Template))
    {
        return false;
    }
    auto* System = NewObject<UNiagaraSystem>();
    UNiagaraSystemFactoryNew::InitializeSystem(System, true);
    FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Template, Template->GetExposedVersion().VersionGuid);
    System->GetEmitterHandles()[0].GetEmitterData()->SimTarget = ENiagaraSimTarget::CPUSim;
    System->GetEmitterHandles()[0].SetIsEnabled(false, *System, false);
    NiagaraCompilation::Request(System);
    if (!TestTrue(TEXT("system compiles with its emitter disabled"), NiagaraCompilation::Wait(System)))
    {
        return false;
    }
    auto* Script = System->GetEmitterHandles()[0].GetEmitterData()->SpawnScriptProps.Script.Get();
    auto& Executable = Script->GetVMExecutableData();
    Executable.ByteCode.Reset();
    Executable.ExperimentalContextData.Reset();
    Executable.LastCompileStatus = ENiagaraScriptCompileStatus::NCS_Error;
    Executable.ErrorMsg = TEXT("Nexus fixture: disabled emitter has no valid executable");
    TestFalse(TEXT("disabled CPU script has genuinely invalid bytecode"), Script->DidScriptCompilationSucceed(false));
    TestTrue(TEXT("native system validity excludes disabled emitter execution"), NiagaraCompilation::Runnable(System));
    const auto Status = InspectAssetDiagnostics(System, System->GetPathName());
    TestTrue(TEXT("generic diagnostics follow native runnable state"), Status.bOk);
    TestEqual(TEXT("disabled script errors are not blocking"), Status.ErrorCount, 0);
    bool bRetained = false;
    for (const auto& Value : Status.Details->GetArrayField(TEXT("compile_scripts")))
    {
        const auto Row = Value->AsObject();
        if (Row->GetStringField(TEXT("script")) != Script->GetPathName())
        {
            continue;
        }
        bRetained = true;
        TestFalse(TEXT("historical script is marked inactive"), Row->GetBoolField(TEXT("participates")));
        TestFalse(TEXT("inactive error is not marked blocking"), Row->GetBoolField(TEXT("blocking")));
    }
    TestTrue(TEXT("inactive script evidence is retained"), bRetained);
    return true;
}
#endif

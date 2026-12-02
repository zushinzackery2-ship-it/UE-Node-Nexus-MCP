#include "NexusNiagaraAssetCompilation.h"

#include "NexusNiagaraCompilation.h"
#include "NiagaraShared.h"
#include "NiagaraSystem.h"
#include "UeNodeNexusBridgeJson.h"
#include "UObject/StrongObjectPtr.h"

namespace UeNodeNexusBridge::NiagaraCompilation
{
FBridgeAssetCompileDiagnostics Collect(UObject* Asset, const FString& AssetPath, bool bRun)
{
    FBridgeAssetCompileDiagnostics Result;
    UNiagaraSystem* System = Cast<UNiagaraSystem>(Asset);
    if (!System)
    {
        return Result;
    }
    TStrongObjectPtr<UNiagaraSystem> Owner(System);
    const double Started = FPlatformTime::Seconds();
    const bool bRequested = bRun && Request(System);
    if (bRun)
    {
        Wait(System);
    }
    Result.bSupported = true;
    Result.bRan = bRun;
    Result.AssetClass = System->GetClass()->GetPathName();
    Result.ReadinessScope = TEXT("niagara_system_scripts_cpu_gpu");
    Result.Details = MakeShared<FJsonObject>();
    Result.Details->SetBoolField(TEXT("request_submitted"), bRequested);
    AppendStatus(System, Result.Details);
    const auto Scripts = Diagnostics(System);
    Result.Details->SetArrayField(TEXT("compile_scripts"), Scripts);
    for (const auto& Value : Scripts)
    {
        const auto Script = Value->AsObject();
        const bool bBlocking = Script->GetBoolField(TEXT("blocking"));
        if (!Script->GetBoolField(TEXT("participates")))
        {
            continue;
        }
        bool bScriptError = false;
        for (const auto& EventValue : Script->GetArrayField(TEXT("events")))
        {
            const auto Event = EventValue->AsObject();
            const auto Severity = static_cast<FNiagaraCompileEventSeverity>(Event->GetIntegerField(TEXT("severity")));
            if (Severity != FNiagaraCompileEventSeverity::Error && Severity != FNiagaraCompileEventSeverity::Warning)
            {
                continue;
            }
            const bool bError = Severity == FNiagaraCompileEventSeverity::Error;
            if (bError && !bBlocking)
            {
                continue;
            }
            bScriptError |= bError;
            Result.ErrorCount += bError ? 1 : 0;
            Result.WarningCount += bError ? 0 : 1;
            auto Diagnostic = MakeDiagnostic(bError ? TEXT("error") : TEXT("warning"), TEXT("niagara_compile_message"),
                Event->GetStringField(TEXT("message")), AssetPath, TEXT("Unreal.NiagaraCompiler"));
            Diagnostic->SetStringField(TEXT("script"), Script->GetStringField(TEXT("script")));
            Result.Diagnostics.Add(MakeShared<FJsonValueObject>(Diagnostic));
        }
        if (!bScriptError && bBlocking)
        {
            FString Message = Script->GetStringField(TEXT("error_message"));
            auto Diagnostic = MakeDiagnostic(TEXT("error"), TEXT("niagara_compile_message"),
                Message.IsEmpty() ? TEXT("Niagara script compilation failed") : Message, AssetPath, TEXT("Unreal.NiagaraCompiler"));
            Diagnostic->SetStringField(TEXT("script"), Script->GetStringField(TEXT("script")));
            Result.Diagnostics.Add(MakeShared<FJsonValueObject>(Diagnostic));
            ++Result.ErrorCount;
        }
    }
    const bool bReady = Runnable(System);
    Result.bShaderReady = bReady;
    Result.bRenderReady = bRun && bReady;
    Result.bOk = bReady;
    Result.State = Result.bOk ? TEXT("ready") : (bRun || Result.ErrorCount > 0 ? TEXT("failed") : TEXT("pending"));
    if (bRun && !Result.bOk && Result.ErrorCount == 0)
    {
        Result.ErrorCount = 1;
        Result.Diagnostics.Add(MakeShared<FJsonValueObject>(MakeDiagnostic(TEXT("error"), TEXT("niagara_compile_not_ready"),
            TEXT("Niagara system is not valid and ready after CPU and GPU compilation completed"), AssetPath,
            TEXT("Unreal.NiagaraCompiler"))));
    }
    Result.DurationMs = (FPlatformTime::Seconds() - Started) * 1000.0;
    return Result;
}
}

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Diagnostics/NexusAssetCompilation.h"

class UObject;

namespace UeNodeNexusBridge
{
struct FBridgeDiagnosticsResult
{
    bool bOk = true;
    FString ErrorCode;
    FString ErrorMessage;
    FString Scope;
    int32 AssetsScanned = 0;
    int32 AssetsSupported = 0;
    int32 AssetsUnsupported = 0;
    int32 AssetsFailedToLoad = 0;
    int32 AssetsNotLoaded = 0;
    TSharedPtr<FJsonObject> Runtime;
    bool bInspectAssets = true;
    TArray<TSharedPtr<FJsonValue>> Diagnostics;
};

FBridgeDiagnosticsResult CollectBridgeDiagnostics(const TSharedPtr<FJsonObject>& Payload);
void AddMaterialCompileDiagnostics(const TArray<FString>& CompileErrors, const FString& AssetPath, TArray<TSharedPtr<FJsonValue>>& Diagnostics);
}

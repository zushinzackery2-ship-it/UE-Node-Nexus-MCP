#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "UObject/TopLevelAssetPath.h"

namespace UeNodeNexusBridge
{
struct FBridgeAssetCompileDiagnostics
{
    bool bSupported = false;
    bool bRan = false;
    bool bOk = false;
    bool bShaderReady = false;
    bool bRenderReady = false;
    FString State = TEXT("not_requested");
    double DurationMs = 0.0;
    int32 ErrorCount = 0;
    int32 WarningCount = 0;
    FString AssetClass;
    FString ReadinessScope = TEXT("target_resources_rhi_submission");
    TSharedPtr<FJsonObject> Details;
    TArray<TSharedPtr<FJsonValue>> Diagnostics;
};

using FAssetCompileHandler = TFunction<FBridgeAssetCompileDiagnostics(UObject*, const FString&, bool)>;

// Register and dispatch on the game thread; optional domains own their handlers.
UENODENEXUSBRIDGE_API bool RegisterAssetCompileHandler(FTopLevelAssetPath ClassPath, FAssetCompileHandler Handler);
UENODENEXUSBRIDGE_API void UnregisterAssetCompileHandler(FTopLevelAssetPath ClassPath);
UENODENEXUSBRIDGE_API bool DispatchAssetCompileHandler(UObject* Asset, const FString& AssetPath, bool bRun,
    FBridgeAssetCompileDiagnostics& Result);
UENODENEXUSBRIDGE_API FBridgeAssetCompileDiagnostics CollectAssetCompileDiagnostics(UObject* Asset, const FString& AssetPath, bool bMarkMaterialDirty);
UENODENEXUSBRIDGE_API FBridgeAssetCompileDiagnostics InspectAssetDiagnostics(UObject* Asset, const FString& AssetPath);
UENODENEXUSBRIDGE_API TSharedPtr<FJsonObject> CompileDiagnosticsJson(const FBridgeAssetCompileDiagnostics& Result, bool bRequested);
}

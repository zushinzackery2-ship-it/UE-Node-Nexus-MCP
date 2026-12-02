#pragma once

#include "Diagnostics/NexusAssetCompilation.h"

namespace UeNodeNexusBridge::NiagaraCompilation
{
FBridgeAssetCompileDiagnostics Collect(UObject* Asset, const FString& AssetPath, bool bRun);
}

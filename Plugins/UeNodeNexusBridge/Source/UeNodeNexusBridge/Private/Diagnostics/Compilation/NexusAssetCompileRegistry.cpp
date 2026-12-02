#include "Diagnostics/NexusAssetCompilation.h"

#include "UObject/Class.h"

namespace UeNodeNexusBridge
{
namespace
{
TMap<FTopLevelAssetPath, FAssetCompileHandler>& Handlers()
{
    static TMap<FTopLevelAssetPath, FAssetCompileHandler> Registry;
    return Registry;
}
}

bool RegisterAssetCompileHandler(FTopLevelAssetPath ClassPath, FAssetCompileHandler Handler)
{
    check(IsInGameThread());
    if (ClassPath.IsNull() || !Handler || Handlers().Contains(ClassPath))
    {
        return false;
    }
    Handlers().Add(ClassPath, MoveTemp(Handler));
    return true;
}

void UnregisterAssetCompileHandler(FTopLevelAssetPath ClassPath)
{
    check(IsInGameThread());
    Handlers().Remove(ClassPath);
}

bool DispatchAssetCompileHandler(UObject* Asset, const FString& AssetPath, bool bRun,
    FBridgeAssetCompileDiagnostics& Result)
{
    check(IsInGameThread());
    for (UClass* Class = Asset ? Asset->GetClass() : nullptr; Class; Class = Class->GetSuperClass())
    {
        const auto* Handler = Handlers().Find(Class->GetClassPathName());
        if (Handler)
        {
            Result = (*Handler)(Asset, AssetPath, bRun);
            return true;
        }
    }
    return false;
}
}

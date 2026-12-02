#include "NexusClassResolution.h"

#include "UObject/Class.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"

namespace UeNodeNexusBridge
{
UClass* ResolveClassByNameOrPath(const FString& Text)
{
    if (Text.IsEmpty())
    {
        return nullptr;
    }
    FString Path = Text;
    if (!Path.StartsWith(TEXT("/")))
    {
        // The registered type map accepts the same aliases as schema. Passing
        // that alias to TryFindType instead would emit a warning before lookup.
        const auto TypePath = UClass::TryConvertShortTypeNameToPathName<UClass>(Text, ELogVerbosity::Error);
        if (TypePath.IsNull())
        {
            return nullptr;
        }
        Path = TypePath.ToString();
    }
    if (UClass* Loaded = LoadObject<UClass>(nullptr, *Path))
    {
        return Loaded;
    }
    return Path.EndsWith(TEXT("_C")) ? nullptr : LoadObject<UClass>(nullptr, *(Path + TEXT("_C")));
}
}

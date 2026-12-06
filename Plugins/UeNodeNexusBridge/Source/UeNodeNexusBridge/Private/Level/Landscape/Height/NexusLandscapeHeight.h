#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class ALandscape;
class ULandscapeComponent;
class ULandscapeInfo;

namespace UeNodeNexusBridge::LandscapeHeight
{
struct FRegion
{
    ALandscape* Landscape = nullptr;
    ULandscapeInfo* Info = nullptr;
    FTransform ToWorld;
    FIntRect Bounds;
    FIntRect EditBounds;
    FGuid Layer;
    FString LayerName;
    TArray<ULandscapeComponent*> Components;
};

bool Resolve(const FJsonObject& Payload, bool bWrite, FRegion& Region, FString& Error);
bool ResolveLayer(const FJsonObject& Payload, bool bWrite, FRegion& Region, FString& Error);
bool Read(const FRegion& Region, const FIntRect& Bounds, TArray<uint16>& Values, FString& Error);
void Write(const FRegion& Region, const TArray<uint16>& Values);
FString Revision(const FRegion& Region, const TArray<uint16>& Values);
bool Decode(const FJsonObject& Payload, const FRegion& Region, TArray<uint16>& Values, FString& Error);
bool Encode(const FJsonObject& Payload, const FRegion& Region, const TArray<uint16>& Values, FJsonObject& Result, FString& Error);
TSharedRef<FJsonObject> Describe(const FRegion& Region, const TArray<uint16>& Samples);
}

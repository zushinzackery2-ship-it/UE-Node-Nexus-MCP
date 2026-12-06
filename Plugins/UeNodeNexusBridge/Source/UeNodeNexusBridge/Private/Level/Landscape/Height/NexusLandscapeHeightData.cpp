#include "NexusLandscapeHeight.h"

#include "Engine/Texture2D.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeDataAccess.h"
#include "LandscapeEdit.h"
#include "LandscapeEditLayer.h"
#include "Misc/ScopeExit.h"
#include "UeNodeNexusCollaboration.h"
#include "UeNodeNexusBridgeJson.h"

namespace UeNodeNexusBridge::LandscapeHeight
{
namespace
{
bool ReadComponentHeight(ULandscapeComponent* Component, const FGuid& Layer, const FIntRect& Bounds, TArray<uint16>& Values)
{
    UTexture2D* Texture = Component->GetHeightmap(Layer);
    if (!Texture || Texture->Source.GetFormat() != TSF_BGRA8)
    {
        return false;
    }
    const FIntPoint Base = Component->GetSectionBase();
    const int32 SizeX = Texture->Source.GetSizeX(), SizeY = Texture->Source.GetSizeY();
    const int32 OffsetX = FMath::RoundToInt(Component->HeightmapScaleBias.Z * SizeX);
    const int32 OffsetY = FMath::RoundToInt(Component->HeightmapScaleBias.W * SizeY);
    const int32 MinX = FMath::Max(Bounds.Min.X, Base.X);
    const int32 MinY = FMath::Max(Bounds.Min.Y, Base.Y);
    const int32 MaxX = FMath::Min(Bounds.Max.X, Base.X + Component->ComponentSizeQuads);
    const int32 MaxY = FMath::Min(Bounds.Max.Y, Base.Y + Component->ComponentSizeQuads);
    FLandscapeComponentDataInterfaceBase Mapping(Component, 0, false);
    const auto* Colors = reinterpret_cast<const FColor*>(Texture->Source.LockMipReadOnly(0));
    if (!Colors)
    {
        return false;
    }
    ON_SCOPE_EXIT { Texture->Source.UnlockMip(0); };
    for (int32 Y = MinY; Y <= MaxY; ++Y)
    {
        for (int32 X = MinX; X <= MaxX; ++X)
        {
            int32 U, V;
            Mapping.VertexXYToTexelXY(X - Base.X, Y - Base.Y, U, V);
            U += OffsetX;
            V += OffsetY;
            if (U < 0 || V < 0 || U >= SizeX || V >= SizeY)
            {
                return false;
            }
            const FColor& Color = Colors[U + V * SizeX];
            Values[(Y - Bounds.Min.Y) * (Bounds.Width() + 1) + X - Bounds.Min.X] = uint16(Color.R << 8) | Color.G;
        }
    }
    return true;
}
}

bool Read(const FRegion& Region, const FIntRect& Bounds, TArray<uint16>& Values, FString& Error)
{
    Values.SetNumZeroed((Bounds.Width() + 1) * (Bounds.Height() + 1));
    for (ULandscapeComponent* Component : Region.Components)
    {
        if (!ReadComponentHeight(Component, Region.Layer, Bounds, Values))
        {
            Error = TEXT("heightmap source is inaccessible for ") + Component->GetPathName();
            return false;
        }
    }
    return true;
}

void Write(const FRegion& Region, const TArray<uint16>& Values)
{
    const FIntRect& R = Region.EditBounds;
    FLandscapeEditDataInterface Edit(Region.Info, Region.Layer, true);
    Edit.SetHeightData(R.Min.X, R.Min.Y, R.Max.X, R.Max.Y, Values.GetData(), R.Width() + 1, false);
    Edit.Flush();
}

FString Revision(const FRegion& Region, const TArray<uint16>& Values)
{
    auto State = MakeShared<FJsonObject>();
    State->SetStringField(TEXT("landscape"), Region.Landscape->GetLandscapeGuid().ToString());
    State->SetStringField(TEXT("layer"), Region.Layer.ToString());
    State->SetStringField(TEXT("layer_name"), Region.LayerName);
    if (const ULandscapeEditLayerBase* Layer = Region.Landscape->GetEditLayerConst(Region.Layer); Region.Layer.IsValid() && Layer)
    {
        State->SetBoolField(TEXT("layer_locked"), Layer->IsLocked());
        State->SetBoolField(TEXT("layer_visible"), Layer->IsVisible());
        State->SetNumberField(TEXT("layer_index"), Region.Landscape->GetLayerIndex(Region.Layer));
        State->SetNumberField(TEXT("layer_height_alpha"), Layer->GetAlphaForTargetType(ELandscapeToolTargetType::Heightmap));
    }
    State->SetStringField(TEXT("transform"), Region.ToWorld.ToString());
    State->SetNumberField(TEXT("quads_per_component"), Region.Landscape->ComponentSizeQuads);
    State->SetObjectField(TEXT("region"), Describe(Region, Values));
    State->SetStringField(TEXT("samples"), FMD5::HashBytes(reinterpret_cast<const uint8*>(Values.GetData()), Values.Num() * sizeof(uint16)));
    return Collaboration::ContentDigest(State);
}
}

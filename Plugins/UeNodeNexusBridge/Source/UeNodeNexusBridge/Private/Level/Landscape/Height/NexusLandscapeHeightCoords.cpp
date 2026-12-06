#include "NexusLandscapeHeight.h"

#include "Editor.h"
#include "Engine/World.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeDataAccess.h"
#include "LandscapeInfo.h"
#include "LandscapeProxy.h"
#include "UeNodeNexusBridgeObjectHelpers.h"

namespace UeNodeNexusBridge::LandscapeHeight
{
namespace
{
bool BoundsFromRequest(const FJsonObject& Payload, const FTransform& ToWorld, FIntRect& Bounds)
{
    const TSharedPtr<FJsonObject>* Input = nullptr;
    if (!Payload.TryGetObjectField(TEXT("region"), Input) || !Input->IsValid())
    {
        return false;
    }
    FString Space = TEXT("vertex");
    (*Input)->TryGetStringField(TEXT("space"), Space);
    double MinX, MinY, MaxX, MaxY;
    if (!(*Input)->TryGetNumberField(TEXT("min_x"), MinX) || !(*Input)->TryGetNumberField(TEXT("min_y"), MinY)
        || !(*Input)->TryGetNumberField(TEXT("max_x"), MaxX) || !(*Input)->TryGetNumberField(TEXT("max_y"), MaxY)
        || !FMath::IsFinite(MinX) || !FMath::IsFinite(MinY) || !FMath::IsFinite(MaxX) || !FMath::IsFinite(MaxY)
        || MinX > MaxX || MinY > MaxY)
    {
        return false;
    }
    if (Space == TEXT("world"))
    {
        const FVector XAxis = ToWorld.TransformVector(FVector::XAxisVector);
        const FVector YAxis = ToWorld.TransformVector(FVector::YAxisVector);
        const FVector Origin = ToWorld.GetLocation();
        const double Determinant = XAxis.X * YAxis.Y - XAxis.Y * YAxis.X;
        if (FMath::IsNearlyZero(Determinant))
        {
            return false;
        }
        FBox2D Grid(ForceInit);
        for (const double X : {MinX, MaxX})
        {
            for (const double Y : {MinY, MaxY})
            {
                const double DX = X - Origin.X, DY = Y - Origin.Y;
                Grid += FVector2D((DX * YAxis.Y - DY * YAxis.X) / Determinant,
                    (DY * XAxis.X - DX * XAxis.Y) / Determinant);
            }
        }
        MinX = FMath::CeilToDouble(Grid.Min.X);
        MinY = FMath::CeilToDouble(Grid.Min.Y);
        MaxX = FMath::FloorToDouble(Grid.Max.X);
        MaxY = FMath::FloorToDouble(Grid.Max.Y);
    }
    else if (Space != TEXT("vertex"))
    {
        return false;
    }
    for (double Value : {MinX, MinY, MaxX, MaxY})
    {
        if (!FMath::IsFinite(Value) || FMath::Abs(Value) > 1000000000.0 || Value != FMath::FloorToDouble(Value))
        {
            return false;
        }
    }
    Bounds = FIntRect(static_cast<int32>(MinX), static_cast<int32>(MinY), static_cast<int32>(MaxX), static_cast<int32>(MaxY));
    return Bounds.Min.X <= Bounds.Max.X && Bounds.Min.Y <= Bounds.Max.Y
        && (int64(Bounds.Width()) + 1) * (int64(Bounds.Height()) + 1) <= 1048576;
}
}

bool Resolve(const FJsonObject& Payload, bool bWrite, FRegion& Region, FString& Error)
{
    FString Path;
    Payload.TryGetStringField(TEXT("actor_path"), Path);
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    ALandscapeProxy* Proxy = Path.IsEmpty() ? nullptr : FindObject<ALandscapeProxy>(nullptr, *Path);
    if (!World || !Proxy || Proxy->GetWorld() != World || !(Region.Landscape = Proxy->GetLandscapeActor())
        || !(Region.Info = Region.Landscape->GetLandscapeInfo()))
    {
        Error = TEXT("actor_path must identify a loaded Landscape with its root actor in the editor world");
        return false;
    }
    Region.ToWorld = Region.Landscape->LandscapeActorToWorld();
    FIntRect Extent;
    if (!BoundsFromRequest(Payload, Region.ToWorld, Region.Bounds) || !Region.Info->GetLandscapeExtent(Extent)
        || Region.Bounds.Min.X < Extent.Min.X || Region.Bounds.Min.Y < Extent.Min.Y
        || Region.Bounds.Max.X > Extent.Max.X || Region.Bounds.Max.Y > Extent.Max.Y)
    {
        Error = TEXT("region must describe up to 1048576 loaded landscape vertices within the landscape extent");
        return false;
    }
    if (!ResolveLayer(Payload, bWrite, Region, Error))
    {
        return false;
    }
    Region.EditBounds = Region.Bounds;
    if (bWrite)
    {
        // A border vertex lives in both neighboring textures.
        Region.EditBounds.Min = FIntPoint(FMath::Max(Extent.Min.X, Region.Bounds.Min.X - 1),
                                         FMath::Max(Extent.Min.Y, Region.Bounds.Min.Y - 1));
        Region.EditBounds.Max = FIntPoint(FMath::Min(Extent.Max.X, Region.Bounds.Max.X + 1),
                                         FMath::Min(Extent.Max.Y, Region.Bounds.Max.Y + 1));
    }
    const int32 Quads = Region.Landscape->ComponentSizeQuads;
    if (Quads <= 0)
    {
        Error = TEXT("invalid Landscape component topology");
        return false;
    }
    const FIntRect& Bounds = Region.EditBounds;
    const int32 LastX = FMath::FloorToInt(double(FMath::Min(Bounds.Max.X, Extent.Max.X - 1)) / Quads);
    const int32 LastY = FMath::FloorToInt(double(FMath::Min(Bounds.Max.Y, Extent.Max.Y - 1)) / Quads);
    for (int32 Y = FMath::FloorToInt(double(FMath::Min(Bounds.Min.Y, Extent.Max.Y - 1)) / Quads); Y <= LastY; ++Y)
    {
        for (int32 X = FMath::FloorToInt(double(FMath::Min(Bounds.Min.X, Extent.Max.X - 1)) / Quads); X <= LastX; ++X)
        {
            auto* Component = Region.Info->XYtoComponentMap.FindRef(FIntPoint(X, Y));
            const auto* LayerData = Component && Region.Layer.IsValid() ? Component->GetLayerData(Region.Layer) : nullptr;
            if (!IsValid(Component) || (Region.Layer.IsValid() && (!LayerData || !LayerData->HeightmapData.Texture)))
            {
                Error = FString::Printf(TEXT("region touches unloaded height data at component (%d, %d)"), X, Y);
                return false;
            }
            Region.Components.Add(Component);
        }
    }
    return true;
}

TSharedRef<FJsonObject> Describe(const FRegion& Region, const TArray<uint16>& Samples)
{
    const auto Result = MakeShared<FJsonObject>();
    Result->SetNumberField(TEXT("min_x"), Region.Bounds.Min.X);
    Result->SetNumberField(TEXT("min_y"), Region.Bounds.Min.Y);
    Result->SetNumberField(TEXT("max_x"), Region.Bounds.Max.X);
    Result->SetNumberField(TEXT("max_y"), Region.Bounds.Max.Y);
    Result->SetNumberField(TEXT("width"), Region.Bounds.Width() + 1);
    Result->SetNumberField(TEXT("height"), Region.Bounds.Height() + 1);
    FBox Box(ForceInit);
    uint16 Low = MAX_uint16, High = 0;
    for (uint16 Value : Samples)
    {
        Low = FMath::Min(Low, Value);
        High = FMath::Max(High, Value);
    }
    for (int32 X : {Region.Bounds.Min.X, Region.Bounds.Max.X})
    {
        for (int32 Y : {Region.Bounds.Min.Y, Region.Bounds.Max.Y})
        {
            Box += Region.ToWorld.TransformPosition(FVector(X, Y, LandscapeDataAccess::GetLocalHeight(Low)));
            Box += Region.ToWorld.TransformPosition(FVector(X, Y, LandscapeDataAccess::GetLocalHeight(High)));
        }
    }
    auto WorldBounds = MakeShared<FJsonObject>();
    WorldBounds->SetObjectField(TEXT("min"), MakeVectorJson(Box.Min));
    WorldBounds->SetObjectField(TEXT("max"), MakeVectorJson(Box.Max));
    Result->SetObjectField(TEXT("world_bounds"), WorldBounds);
    return Result;
}
}

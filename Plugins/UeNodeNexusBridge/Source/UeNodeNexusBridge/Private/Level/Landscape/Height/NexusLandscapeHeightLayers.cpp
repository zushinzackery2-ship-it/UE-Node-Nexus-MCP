#include "NexusLandscapeHeight.h"

#include "Landscape.h"
#include "LandscapeEditLayer.h"

namespace UeNodeNexusBridge::LandscapeHeight
{
bool ResolveLayer(const FJsonObject& Payload, bool bWrite, FRegion& Region, FString& Error)
{
    FString Layer;
    Payload.TryGetStringField(TEXT("edit_layer"), Layer);
    if (Layer.IsEmpty())
    {
        bool bAllowBase = false;
        Payload.TryGetBoolField(TEXT("allow_base_layer"), bAllowBase);
        if (!bWrite)
        {
            Region.LayerName = TEXT("composite");
            return true;
        }
        if (!bAllowBase || !Region.Landscape->GetEditLayerConst(0))
        {
            Error = TEXT("write requires an editable edit_layer or explicit allow_base_layer");
            return false;
        }
        Layer = Region.Landscape->GetEditLayerConst(0)->GetName().ToString();
    }
    FGuid LayerGuid;
    const ULandscapeEditLayerBase* EditorLayer = FGuid::Parse(Layer, LayerGuid)
        ? Region.Landscape->GetEditLayerConst(LayerGuid) : Region.Landscape->GetEditLayerConst(FName(*Layer));
    if (!EditorLayer)
    {
        Error = TEXT("Landscape edit layer was not found: ") + Layer;
        return false;
    }
    if (!EditorLayer->SupportsTargetType(ELandscapeToolTargetType::Heightmap)
        || (bWrite && (!EditorLayer->SupportsEditingTools() || EditorLayer->IsLocked())))
    {
        Error = TEXT("Landscape edit layer does not permit this height operation: ") + Layer;
        return false;
    }
    Region.LayerName = EditorLayer->GetName().ToString();
    Region.Layer = EditorLayer->GetGuid();
    return true;
}
}

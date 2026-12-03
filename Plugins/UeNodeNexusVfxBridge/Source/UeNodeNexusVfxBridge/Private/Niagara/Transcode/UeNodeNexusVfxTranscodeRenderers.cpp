#include "UeNodeNexusVfxTranscode.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraSystem.h"
#include "UeNodeNexusBridgeTranscodeApi.h"
#include "UeNodeNexusNiagaraOps.h"

namespace UeNodeNexusBridge::VfxTranscode
{
using namespace Transcode;

void ApplyNiagaraRenderer(UNiagaraSystem* System, int32 Emitter, const TSharedPtr<FJsonObject>& Op,
    int32 Index, FApplyContext& Context)
{
    const FString Verb = Op->GetStringField(TEXT("op"));
    const auto Str = [](const TSharedPtr<FJsonObject>& Value, const TCHAR* Field)
    {
        FString Text;
        Value->TryGetStringField(Field, Text);
        return Text;
    };
    FString Error;
    TSharedPtr<FJsonObject> Data;
    const FString Id = Str(Op, TEXT("id"));
    if (Verb == TEXT("ns_renderer_add"))
    {
        auto Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("asset_path"), System->GetPathName());
        Payload->SetNumberField(TEXT("emitter_index"), Emitter);
        FString Type = Str(Op, TEXT("class"));
        Type.RemoveFromStart(TEXT("Niagara"));
        Type.RemoveFromEnd(TEXT("RendererProperties"));
        Payload->SetStringField(TEXT("renderer_type"), Type.ToLower());
        if (Reenter(TEXT("niagara_renderer_create"), &HandleNiagaraRendererCreate, Payload, Index, Context, Data))
        {
            FVersionedNiagaraEmitterData* EmitterData = System->GetEmitterHandles()[Emitter].GetEmitterData();
            if (EmitterData && EmitterData->GetRenderers().Num() > 0)
            {
                const FString Guid = EmitterData->GetRenderers().Last()->GetMergeId().ToString(EGuidFormats::DigitsWithHyphens);
                Context.Ids.Add(Id, Guid);
                Context.Created.Add(Id, Guid);
            }
        }
        return;
    }
    const FString* Guid = Context.Ids.Find(Id);
    UNiagaraRendererProperties* Renderer = Guid ? FindRenderer(System, Emitter, *Guid) : nullptr;
    if (Renderer == nullptr) { Context.Fail(Index, TEXT("renderer_not_found"), FString::Printf(TEXT("renderer not found: %s"), *Id)); return; }
    if (Verb == TEXT("ns_renderer_remove"))
    {
        FNiagaraEmitterHandle& Handle = System->GetEmitterHandles()[Emitter];
        Handle.GetInstance().Emitter->RemoveRenderer(Renderer, Handle.GetInstance().Version);
        Context.bChanged = true;
        return;
    }
    if (!ImportPropertyValue(Renderer, Str(Op, TEXT("name")), Str(Op, TEXT("value")), Error)) { Context.Fail(Index, TEXT("prop_failed"), Error); return; }
    Context.bChanged = true;
    return;

}
}

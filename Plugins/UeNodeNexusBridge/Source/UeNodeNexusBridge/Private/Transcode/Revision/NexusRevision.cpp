#include "UeNodeNexusCollaboration.h"
#include "NexusBlueprintRevision.h"

#include "Level/Scene/NexusSceneWorld.h"
#include "UeNodeNexusBridgeTranscode.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonWriter.h"
#include "UObject/SoftObjectPath.h"

namespace UeNodeNexusBridge::Collaboration
{
namespace
{
struct FObservedAsset
{
    FObserver Observer;
    FCheckpointPreparation Preparation;
};

TMap<FString, FObservedAsset> Observers;

FString Quote(const FString& Text)
{
    FString Result;
    const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Result);
    Writer->WriteValue(Text);
    Writer->Close();
    return Result;
}

FString CanonicalValue(const TSharedPtr<FJsonValue>& Value)
{
    if (!Value.IsValid() || Value->Type == EJson::Null)
    {
        return TEXT("null");
    }
    if (Value->Type == EJson::Object)
    {
        TArray<FString> Keys;
        for (const auto& Field : Value->AsObject()->Values)
        {
            Keys.Emplace(*Field.Key);
        }
        Keys.Sort();
        TArray<FString> Fields;
        for (const FString& Key : Keys)
        {
            Fields.Add(Quote(Key) + TEXT(":") + CanonicalValue(Value->AsObject()->TryGetField(Key)));
        }
        return TEXT("{") + FString::Join(Fields, TEXT(",")) + TEXT("}");
    }
    if (Value->Type == EJson::Array)
    {
        TArray<FString> Values;
        for (const auto& Item : Value->AsArray())
        {
            Values.Add(CanonicalValue(Item));
        }
        return TEXT("[") + FString::Join(Values, TEXT(",")) + TEXT("]");
    }
    if (Value->Type == EJson::String)
    {
        return Quote(Value->AsString());
    }
    if (Value->Type == EJson::Boolean)
    {
        return Value->AsBool() ? TEXT("true") : TEXT("false");
    }
    return FString::Printf(TEXT("%.17g"), Value->AsNumber());
}
}

FString EditorEpoch()
{
    static const FString Epoch = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    return Epoch;
}

FString ContentDigest(const FJson& Json)
{
    const FString Canonical = CanonicalValue(MakeShared<FJsonValueObject>(Json));
    const FTCHARToUTF8 Bytes(*Canonical);
    return FMD5::HashBytes(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length());
}

FJson StampRaw(const FJson& Raw)
{
    if (!Raw.IsValid())
    {
        return Raw;
    }
    const FJson Stable = Raw->HasField(TEXT("blueprint")) ? BlueprintRevisionState(Raw) : MakeShared<FJsonObject>(*Raw);
    for (const TCHAR* Key : { TEXT("dirty"), TEXT("saved_hash"), TEXT("exported_at"), TEXT("generated_at"), TEXT("revision"), TEXT("live_revision"), TEXT("content_revision"), TEXT("editor_epoch"), TEXT("request_token"), TEXT("apply_id") })
    {
        Stable->RemoveField(Key);
    }
    Stable->SetStringField(TEXT("environment"), Transcode::SchemaKey());
    const FString Content = ContentDigest(Stable);
    const FString Revision = EditorEpoch() + TEXT(":") + Content;
    Raw->SetStringField(TEXT("content_revision"), Content);
    Raw->SetStringField(TEXT("live_revision"), Revision);
    Raw->SetStringField(TEXT("editor_epoch"), EditorEpoch());
    if (!Raw->HasField(TEXT("revision")))
    {
        Raw->SetStringField(TEXT("revision"), Revision);
    }
    return Raw;
}

void RegisterObserver(const FString& Kind, FObserver Observer, FCheckpointPreparation Preparation)
{
    FObservedAsset Provider;
    Provider.Observer = MoveTemp(Observer);
    Provider.Preparation = MoveTemp(Preparation);
    Observers.Add(Kind, MoveTemp(Provider));
}

void UnregisterObserver(const FString& Kind)
{
    Observers.Remove(Kind);
}

bool PrepareCheckpointAsset(const FJson& Request, UObject* Asset, FString& Error)
{
    FString Kind;
    Request->TryGetStringField(TEXT("kind"), Kind);
    const FObservedAsset* Provider = Observers.Find(Kind);
    if (Provider && Provider->Preparation)
    {
        return Provider->Preparation(Asset, Error);
    }
    return true;
}

FJson Observe(const FJson& Request, FString* OutError)
{
    FString Kind, AssetPath;
    Request->TryGetStringField(TEXT("kind"), Kind);
    Request->TryGetStringField(TEXT("asset_path"), AssetPath);
    if (Kind == TEXT("scene"))
    {
        const FJson* Selector = nullptr;
        if (!Request->TryGetObjectField(TEXT("selector"), Selector))
        {
            return nullptr;
        }
        FString Error;
        UWorld* World = Scene::ResolveWorld(Scene::String(*Selector, TEXT("map_path")), Error);
        return World ? StampRaw(Scene::ExportScene(World, *Selector, Error)) : nullptr;
    }
    if (Kind == TEXT("stub"))
    {
        const FAssetData AssetData = FAssetRegistryModule::GetRegistry().GetAssetByObjectPath(FSoftObjectPath(AssetPath));
        if (Transcode::IsAssetDataCurrent(AssetData))
        {
            return StampRaw(Transcode::BuildStubRaw(AssetData));
        }
    }
    const uint32 LoadFlags = Request->HasTypedField<EJson::Boolean>(TEXT("expected_absent"))
        && Request->GetBoolField(TEXT("expected_absent")) ? LOAD_NoWarn | LOAD_Quiet : LOAD_None;
    UObject* Asset = LoadObject<UObject>(nullptr, *AssetPath, nullptr, LoadFlags);
    // ObjectTools deletion only clears RF_Public and RF_Standalone; the object stays in
    // memory until garbage collection, which the deleting apply's own references and the
    // transaction buffer postpone. LoadObject still finds it, but it is no longer an asset.
    if (!IsValid(Asset) || !Asset->IsAsset())
    {
        const FJson Missing = MakeShared<FJsonObject>();
        Missing->SetBoolField(TEXT("exists"), false);
        Missing->SetStringField(TEXT("asset_path"), AssetPath);
        return StampRaw(Missing);
    }
    if (FObservedAsset* Provider = Observers.Find(Kind))
    {
        FString Error;
        const FJson Result = Provider->Observer(Request, Asset, Error);
        if (OutError != nullptr)
        {
            *OutError = Error;
        }
        return StampRaw(Result);
    }
    return StampRaw(Transcode::BuildRawForAsset(Asset, Transcode::KindForClass(Asset->GetClass())));
}
}

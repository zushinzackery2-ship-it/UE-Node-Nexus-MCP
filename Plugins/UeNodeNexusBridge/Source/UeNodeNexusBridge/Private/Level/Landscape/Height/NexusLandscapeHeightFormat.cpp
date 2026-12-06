#include "NexusLandscapeHeight.h"

#include "HAL/FileManager.h"
#include "LandscapeDataAccess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UeNodeNexusBridgeJson.h"
#include "UeNodeNexusBridgeTranscodeApi.h"
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace UeNodeNexusBridge::LandscapeHeight
{
namespace
{
FString SampleDigest(const TArray<uint8>& Bytes)
{
    uint8 Hash[SHA256_DIGEST_LENGTH];
    SHA256(Bytes.GetData(), Bytes.Num(), Hash);
    return BytesToHex(Hash, UE_ARRAY_COUNT(Hash)).ToLower();
}

bool ResolveR16(const FJsonObject& Payload, FString& Path, FString& Error)
{
    if (!Payload.TryGetStringField(TEXT("file_path"), Path) || FPaths::IsRelative(Path)
        || !FPaths::GetExtension(Path).Equals(TEXT("r16"), ESearchCase::IgnoreCase) || !Transcode::IsInsideMirrorRoot(Path))
    {
        Error = TEXT("file_path must name an absolute .r16 file in the registered mirror root");
        return false;
    }
    return true;
}

double HeightCm(const FRegion& Region, int32 Index, uint16 Value)
{
    const FVector Height(0, 0, LandscapeDataAccess::GetLocalHeight(Value));
    if (Region.Layer.IsValid())
    {
        return Region.ToWorld.TransformVector(Height).Z;
    }
    const int32 Width = Region.Bounds.Width() + 1;
    return Region.ToWorld.TransformPosition(Height + FVector(
        Region.Bounds.Min.X + Index % Width, Region.Bounds.Min.Y + Index / Width, 0)).Z;
}
}

bool Decode(const FJsonObject& Payload, const FRegion& Region, TArray<uint16>& Values, FString& Error)
{
    const int32 Count = (Region.Bounds.Width() + 1) * (Region.Bounds.Height() + 1);
    FString Unit = TEXT("uint16");
    Payload.TryGetStringField(TEXT("sample_format"), Unit);
    if (Payload.HasField(TEXT("file_path")))
    {
        FString Path, Expected;
        TArray<uint8> Bytes;
        if (Payload.HasField(TEXT("samples")) || Unit != TEXT("uint16") || !ResolveR16(Payload, Path, Error)
            || !Payload.TryGetStringField(TEXT("sha256"), Expected)
            || IFileManager::Get().FileSize(*Path) != Count * 2
            || !FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.Num() != Count * 2
            || !Expected.Equals(SampleDigest(Bytes), ESearchCase::IgnoreCase))
        {
            if (Error.IsEmpty())
            {
                Error = TEXT("r16 input requires the expected little-endian sample count and SHA-256");
            }
            return false;
        }
        Values.SetNumUninitialized(Count);
        for (int32 Index = 0; Index < Count; ++Index)
        {
            Values[Index] = uint16(Bytes[2 * Index]) | uint16(Bytes[2 * Index + 1] << 8);
        }
        return true;
    }
    const TArray<TSharedPtr<FJsonValue>>* Samples = nullptr;
    if (!Payload.TryGetArrayField(TEXT("samples"), Samples) || Samples->Num() != Count
        || (Unit != TEXT("uint16") && Unit != TEXT("centimeters")))
    {
        Error = TEXT("samples must contain width*height numbers in row-major order");
        return false;
    }
    const double HeightScale = Region.ToWorld.TransformVector(FVector::ZAxisVector).Z;
    Values.Reserve(Count);
    for (int32 Index = 0; Index < Count; ++Index)
    {
        double Value;
        if (Samples->operator[](Index)->TryGetNumber(Value) && FMath::IsFinite(Value))
        {
            const double Quantized = Unit == TEXT("uint16") ? Value
                : FMath::IsNearlyZero(HeightScale) ? -1.0 : FMath::RoundToDouble(Value / HeightScale * 128.0 + 32768.0);
            if (Quantized >= 0.0 && Quantized <= MAX_uint16 && Quantized == FMath::FloorToDouble(Quantized))
            {
                Values.Add(static_cast<uint16>(Quantized));
                continue;
            }
        }
        Error = FString::Printf(TEXT("sample %d is not representable as a Landscape height"), Index);
        return false;
    }
    return true;
}

bool Encode(const FJsonObject& Payload, const FRegion& Region, const TArray<uint16>& Values, FJsonObject& Result, FString& Error)
{
    FString Unit = TEXT("uint16");
    Payload.TryGetStringField(TEXT("sample_format"), Unit);
    if (Unit != TEXT("uint16") && Unit != TEXT("centimeters"))
    {
        Error = TEXT("sample_format must be uint16 or centimeters");
        return false;
    }
    Result.SetStringField(TEXT("sample_format"), Unit);
    if (!Payload.HasField(TEXT("file_path")))
    {
        TArray<TSharedPtr<FJsonValue>> Samples;
        Samples.Reserve(Values.Num());
        for (int32 Index = 0; Index < Values.Num(); ++Index)
        {
            const double Value = Unit == TEXT("uint16") ? double(Values[Index]) : HeightCm(Region, Index, Values[Index]);
            Samples.Add(MakeShared<FJsonValueNumber>(Value));
        }
        Result.SetArrayField(TEXT("samples"), Samples);
        return true;
    }
    FString Path;
    if (Unit != TEXT("uint16") || !ResolveR16(Payload, Path, Error) || IFileManager::Get().FileExists(*Path))
    {
        Error = Error.IsEmpty() ? TEXT("r16 output requires uint16 and an unused file path") : Error;
        return false;
    }
    TArray<uint8> Bytes;
    Bytes.SetNumUninitialized(Values.Num() * 2);
    for (int32 Index = 0; Index < Values.Num(); ++Index)
    {
        Bytes[2 * Index] = uint8(Values[Index]);
        Bytes[2 * Index + 1] = uint8(Values[Index] >> 8);
    }
    const FString Hash = SampleDigest(Bytes);
    auto Metadata = MakeShared<FJsonObject>();
    Metadata->SetStringField(TEXT("sha256"), Hash);
    Metadata->SetStringField(TEXT("encoding"), TEXT("uint16_le"));
    Metadata->SetObjectField(TEXT("region"), Describe(Region, Values));
    Metadata->SetStringField(TEXT("edit_layer"), Region.LayerName);
    if (!FFileHelper::SaveArrayToFile(Bytes, *Path)
        || !FFileHelper::SaveStringToFile(SerializeJsonObjectToString(Metadata), *(Path + TEXT(".json")),
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Error = TEXT("could not write the r16 sample file and metadata");
        return false;
    }
    Result.SetStringField(TEXT("file_path"), Path);
    Result.SetStringField(TEXT("metadata_path"), Path + TEXT(".json"));
    Result.SetStringField(TEXT("sha256"), Hash);
    return true;
}
}

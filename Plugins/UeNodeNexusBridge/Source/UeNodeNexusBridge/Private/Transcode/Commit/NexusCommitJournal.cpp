#include "NexusCommitInternal.h"

#include "UeNodeNexusBridgeTranscodeApi.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace UeNodeNexusBridge::Collaboration
{
FString Text(const FJson& Json, const TCHAR* Key)
{
    FString Result;
    if (Json.IsValid())
    {
        Json->TryGetStringField(Key, Result);
    }
    return Result;
}

bool Flag(const FJson& Json, const TCHAR* Key, bool Default)
{
    if (Json.IsValid())
    {
        Json->TryGetBoolField(Key, Default);
    }
    return Default;
}

FJson Object(const FJson& Json, const TCHAR* Key)
{
    const FJson* Result = nullptr;
    return Json.IsValid() && Json->TryGetObjectField(Key, Result) ? *Result : MakeShared<FJsonObject>();
}

TArray<TSharedPtr<FJsonValue>> Rows(const FJson& Json, const TCHAR* Key)
{
    const TArray<TSharedPtr<FJsonValue>>* Result = nullptr;
    return Json.IsValid() && Json->TryGetArrayField(Key, Result) ? *Result : TArray<TSharedPtr<FJsonValue>>();
}

FString TransactionDirectory(const FString& ApplyId)
{
    if (ApplyId.Len() < 16 || ApplyId.Len() > 64 || !ApplyId.GetCharArray().FilterByPredicate([](TCHAR C)
    {
        return C != 0 && !FChar::IsAlnum(C) && C != TEXT('-');
    }).IsEmpty())
    {
        return FString();
    }
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Nexus/Collaboration") / ApplyId);
}

bool ReadJournal(const FString& File, FJson& Json)
{
    FString Data;
    return FFileHelper::LoadFileToString(Data, *File) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Data), Json);
}

bool WriteJournal(const FString& File, const FJson& Json, FString& Error)
{
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
    FString Data;
    const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Data);
    if (!FJsonSerializer::Serialize(Json.ToSharedRef(), Writer))
    {
        Error = TEXT("journal serialization failed");
        return false;
    }
    const FString Temporary = File + TEXT(".tmp");
    const FTCHARToUTF8 Bytes(*Data);
    TUniquePtr<FArchive> Stream(IFileManager::Get().CreateFileWriter(*Temporary));
    if (!Stream)
    {
        Error = TEXT("cannot create journal: ") + File;
        return false;
    }
    Stream->Serialize(const_cast<ANSICHAR*>(Bytes.Get()), Bytes.Length());
    Stream->Flush();
    const bool bOk = !Stream->IsError() && Stream->Close();
    Stream.Reset();
    if (!bOk || !IFileManager::Get().Move(*File, *Temporary, true, true))
    {
        Error = TEXT("cannot publish journal: ") + File;
        return false;
    }
    return true;
}

bool SaveReceipt(const FJson& Receipt, const FString& Phase, FString& Error)
{
    Receipt->SetStringField(TEXT("phase"), Phase);
    Receipt->SetStringField(TEXT("updated_at"), FDateTime::UtcNow().ToIso8601());
    UE_LOG(LogTemp, Display, TEXT("Nexus apply_id=%s phase=%s"), *Text(Receipt, TEXT("apply_id")), *Phase);
    const FString File = TransactionDirectory(Text(Receipt, TEXT("apply_id"))) / TEXT("receipt.json");
    const bool bDurable = WriteJournal(File, Receipt, Error);
    UpdatePendingReceipt(File, Receipt, bDurable);
    return bDurable;
}

FString BoundRepository(FString* OutProjectId)
{
    FJson Binding;
    if (!ReadJournal(FPaths::ProjectSavedDir() / TEXT("Nexus/collaboration-binding.json"), Binding))
    {
        return FString();
    }
    if (OutProjectId)
    {
        *OutProjectId = Text(Binding, TEXT("project_id"));
    }
    return Text(Binding, TEXT("repository"));
}

bool BindRepository(const FString& Repository, const FString& ProjectId, FString& Error)
{
    FString Normalized = FPaths::ConvertRelativePathToFull(Repository);
    FPaths::NormalizeDirectoryName(Normalized);
    FString ExistingId;
    const FString Existing = BoundRepository(&ExistingId);
    if (!Existing.IsEmpty() && ExistingId != ProjectId)
    {
        Error = TEXT("project_id does not match the existing collaboration binding");
        return false;
    }
    if (!Existing.IsEmpty() && !FPaths::IsSamePath(Existing, Normalized))
    {
        Error = TEXT("editor project is already bound to a different collaboration repository: ") + Existing;
        return false;
    }
    if (!Existing.IsEmpty())
    {
        return true;
    }
    const FJson Binding = MakeShared<FJsonObject>();
    Binding->SetStringField(TEXT("repository"), Normalized);
    Binding->SetStringField(TEXT("project_id"), ProjectId);
    return WriteJournal(FPaths::ProjectSavedDir() / TEXT("Nexus/collaboration-binding.json"), Binding, Error);
}

}

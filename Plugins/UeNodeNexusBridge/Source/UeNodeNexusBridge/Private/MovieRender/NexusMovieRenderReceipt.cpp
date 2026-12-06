#include "NexusMovieRenderRun.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "MoviePipelineQueue.h"
#include "UeNodeNexusBridgeJson.h"

namespace UeNodeNexusBridge::MovieRender
{
FString ReceiptPath(const FString& Id)
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Nexus/RenderQueue") / (Id + TEXT(".json")));
}

bool PersistRun(FRun& Run)
{
    const FString Path = Run.Receipt->GetStringField(TEXT("receipt_path"));
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    const FString Temporary = Path + TEXT(".tmp");
    if (!FFileHelper::SaveStringToFile(SerializeJsonObjectToString(Run.Receipt), *Temporary,
        FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
        || !IFileManager::Get().Move(*Path, *Temporary, true, true))
    {
        Run.Failure = TEXT("mrq_receipt_write_failed");
        UE_LOG(LogTemp, Error, TEXT("Nexus request=%s mrq receipt write failed: %s"), *Run.RequestId, *Path);
        return false;
    }
    return true;
}

static void AppendFiles(FRun& Run, const FString& Shot, const FString& Pass,
    const TArray<FString>& Paths, TArray<TSharedPtr<FJsonValue>>& Files)
{
    for (const FString& Path : Paths)
    {
        const FString Absolute = FPaths::ConvertRelativePathToFull(Path);
        const int64 Size = IFileManager::Get().FileSize(*Absolute);
        auto File = MakeShared<FJsonObject>();
        File->SetStringField(TEXT("path"), Absolute);
        File->SetStringField(TEXT("shot"), Shot);
        File->SetStringField(TEXT("pass"), Pass);
        File->SetNumberField(TEXT("size_bytes"), Size);
        File->SetBoolField(TEXT("exists"), Size >= 0);
        Files.Add(MakeShared<FJsonValueObject>(File));
        if (Size <= 0)
        {
            Run.Failure = TEXT("mrq_output_missing");
        }
    }
}

void RecordOutput(FRun& Run, const FMoviePipelineOutputData& Output)
{
    auto Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("job_name"), Output.Job ? Output.Job->JobName : FString());
    Row->SetStringField(TEXT("job_id"), GetNameSafe(Output.Job));
    Row->SetBoolField(TEXT("success"), Output.bSuccess);
    TArray<TSharedPtr<FJsonValue>> Files;
    for (const auto& Shot : Output.ShotData)
    {
        for (const auto& Pass : Shot.RenderPassData)
        {
            AppendFiles(Run, Shot.Shot.IsValid() ? Shot.Shot->OuterName : FString(), Pass.Key.Name, Pass.Value.FilePaths, Files);
        }
    }
    for (const auto& Shot : Output.GraphData)
    {
        for (const auto& Layer : Shot.RenderLayerData)
        {
            AppendFiles(Run, Shot.Shot.IsValid() ? Shot.Shot->OuterName : FString(), Layer.Key.RootBranchName.ToString(), Layer.Value.FilePaths, Files);
        }
    }
    Row->SetArrayField(TEXT("files"), Files);
    Row->SetNumberField(TEXT("file_count"), Files.Num());
    TArray<TSharedPtr<FJsonValue>> Outputs = Run.Receipt->GetArrayField(TEXT("outputs"));
    Outputs.Add(MakeShared<FJsonValueObject>(Row));
    Run.Receipt->SetArrayField(TEXT("outputs"), Outputs);
    Run.Receipt->SetNumberField(TEXT("file_count"), Run.Receipt->GetNumberField(TEXT("file_count")) + Files.Num());
    ++Run.CompletedJobs;
    Run.Receipt->SetNumberField(TEXT("completed_jobs"), Run.CompletedJobs);
    Run.CurrentJob.Reset();
    if (!Output.bSuccess && !Run.bCancelRequested && Run.Failure.IsEmpty())
    {
        Run.Failure = TEXT("mrq_job_failed");
    }
    UE_LOG(LogTemp, Display, TEXT("Nexus request=%s mrq job=%s success=%d files=%d"),
        *Run.RequestId, *Row->GetStringField(TEXT("job_name")), Output.bSuccess, Files.Num());
    PersistRun(Run);
}
}

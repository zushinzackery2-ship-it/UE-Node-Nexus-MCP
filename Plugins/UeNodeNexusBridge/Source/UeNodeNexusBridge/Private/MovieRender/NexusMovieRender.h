#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UMoviePipelineExecutorJob;
class UMoviePipelinePrimaryConfig;
class UMoviePipelineQueue;
class UMoviePipelineQueueSubsystem;
class UMoviePipelineSetting;

namespace UeNodeNexusBridge::MovieRender
{
using FObject = TSharedPtr<FJsonObject>;
UMoviePipelineQueueSubsystem* Subsystem();
UMoviePipelineExecutorJob* FindJob(const FObject& Payload);
FObject Reply(const FString& Operation, const FString& RequestId, const FObject& Data);
FObject JobJson(UMoviePipelineExecutorJob* Job, bool bSettings = false);
FObject SettingJson(UMoviePipelineSetting* Setting);
FObject QueueJson(bool bSettings = false);
bool IsBusy();
bool ValidateConfig(UMoviePipelinePrimaryConfig* Config, FString& Error);
FObject Queue(const FString& Operation, const FString& RequestId, const FObject& Payload);
FObject Job(const FString& Operation, const FString& RequestId, const FObject& Payload);
FObject Settings(const FString& Operation, const FString& RequestId, const FObject& Payload);
FObject Start(const FString& Operation, const FString& RequestId, const FObject& Payload);
FObject Status(const FString& Operation, const FString& RequestId, const FObject& Payload);
FObject Cancel(const FString& Operation, const FString& RequestId, const FObject& Payload);
void Stop();
}

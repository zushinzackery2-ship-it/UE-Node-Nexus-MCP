#pragma once

#include "Async/Future.h"
#include "Dom/JsonObject.h"
#include "Templates/Function.h"

namespace UeNodeNexusBridge
{
void StartRequestQueue();
void StopRequestQueue();
void PumpRequestQueue();
TFuture<FString> EnqueueBridgeRequest(const TSharedPtr<FJsonObject>& Request, TFunction<void()> Notify = {});
}

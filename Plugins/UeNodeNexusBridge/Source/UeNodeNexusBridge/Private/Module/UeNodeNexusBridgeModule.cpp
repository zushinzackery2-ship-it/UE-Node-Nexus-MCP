#include "UeNodeNexusBridgeModule.h"

#include "UeNodeNexusBridgeAutoIndex.h"
#include "Core/Registry/UeNodeNexusBridgeCoreOperationsRegistry.h"
#include "UeNodeNexusBridgeNamedPipeServer.h"
#include "Transcode/Status/UeNodeNexusBridgeTranscodeWatch.h"
#include "Transcode/Schema/NexusSchema.h"
#include "Level/Instances/NexusInstanceIdentity.h"
#include "Core/BuildInfo/NexusCoreBuildInfo.h"
#include "Core/Warnings/NexusWarningCapture.h"
#include "UeNodeNexusBridgeBuildInfo.h"
#include "Lifecycle/EditorLifecycle.h"
#include "Viewport/Capture/NexusCapture.h"
#include "Diagnostics/Runtime/NexusRuntimeDiagnostics.h"
#include "Diagnostics/Runtime/Validation/NexusRuntimeSmoke.h"
#include "Transport/Dispatch/NexusFrameQueue.h"
#include "Diagnostics/Viewport/NexusViewportShaderPhase.h"
#include "MovieRender/NexusMovieRender.h"

IMPLEMENT_MODULE(FUeNodeNexusBridgeModule, UeNodeNexusBridge)

void FUeNodeNexusBridgeModule::StartupModule()
{
    UeNodeNexusBridge::RegisterCoreBuildIdentity();
    UeNodeNexusBridge::Instances::StartupIdentity();
    UeNodeNexusBridge::Warnings::Startup();
    UeNodeNexusBridge::RuntimeDiagnostics::Start();
    UeNodeNexusBridge::StartupAutoIndex();
    UeNodeNexusBridge::RegisterCoreOperations();
    UeNodeNexusBridge::RegisterAutoIndexOperations();
    UeNodeNexusBridge::Transcode::StartSchemaIdentity();
    UeNodeNexusBridge::StartRequestQueue();
    BridgeServer = MakeUnique<FUeNodeNexusBridgeNamedPipeServer>();
    BridgeServer->Start();
    UeNodeNexusBridge::Lifecycle::Start();
}

void FUeNodeNexusBridgeModule::ShutdownModule()
{
    UeNodeNexusBridge::StopRequestQueue();
    if (BridgeServer.IsValid())
    {
        BridgeServer->Stop();
        BridgeServer.Reset();
    }
    UeNodeNexusBridge::Transcode::StopSchemaIdentity();
    UeNodeNexusBridge::Capture::Stop();
    UeNodeNexusBridge::MovieRender::Stop();
    UeNodeNexusBridge::Diagnostics::StopViewportShaderPhase();
    UeNodeNexusBridge::RuntimeSmoke::Stop();
    UeNodeNexusBridge::Lifecycle::Stop();
    UeNodeNexusBridge::RuntimeDiagnostics::Stop();
    UeNodeNexusBridge::ShutdownTranscodeWatch();
    UeNodeNexusBridge::Instances::ShutdownIdentity();
    UeNodeNexusBridge::UnregisterAutoIndexOperations();
    UeNodeNexusBridge::UnregisterCoreOperations();
    UeNodeNexusBridge::ShutdownAutoIndex();
    UeNodeNexusBridge::Warnings::Shutdown();
    UeNodeNexusBridge::UnregisterBuildIdentity(TEXT("UeNodeNexusBridge"));
}

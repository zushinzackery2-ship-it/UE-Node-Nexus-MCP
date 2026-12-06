#pragma once

#include "MoviePipelinePIEExecutor.h"
#include "MoviePipelineBase.h"
#include "NexusMovieRenderExecutor.generated.h"

// Observe output at the pipeline boundary, before PIE teardown discards graph
// job identity and success from its delayed compatibility callback in UE 5.8.
UCLASS()
class UNexusMovieRenderExecutor : public UMoviePipelinePIEExecutor
{
    GENERATED_BODY()

public:
    UMoviePipelineBase* GetOutputProducer() const
    {
        return ActiveMoviePipeline;
    }

protected:
    // The PIE implementation is not exported by UE's MinimalAPI class.
    bool GetSupportsPostRenderActions_Implementation() override
    {
        return true;
    }
};

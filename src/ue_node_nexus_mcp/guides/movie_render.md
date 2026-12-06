# Movie Render Queue

Use these operations to render existing Level Sequences through Unreal's Movie
Render Queue (MRQ). The bridge enables the MovieRenderPipeline plugin and uses
the editor's queue, so changes are visible in the MRQ window.

Bind the intended project with `bridge_instance_ensure`, then inspect
`movie_render_queue_get`. Preserve jobs belonging to the user when adding work.
`movie_render_queue_load(asset_path=...)` replaces the current queue with the
specified saved MoviePipelineQueue asset. `movie_render_queue_save` writes a
queue asset; replacing an existing asset requires `overwrite=true`.

## Create or edit a job

Call `movie_render_job_set` with the saved sequence and map:

```json
{
  "sequence_path": "/Game/Cinematics/Shot01.Shot01",
  "map_path": "/Game/Maps/Studio.Studio",
  "job_name": "Shot01_Final",
  "preset_path": "/Game/Render/FinalPreset.FinalPreset"
}
```

The returned `job_id` selects a job for subsequent edits, settings and deletion.
Omit `job_id` to create a job; provide it to update the fields supplied.
`enabled` controls whether a job is rendered. `shots` takes the indices returned
by queue inspection, for example `[{"index":0,"enabled":false}]`.
Read IDs again after replacing or reloading the queue.

`preset_path` copies a traditional MoviePipelinePrimaryConfig into the job.
`graph_preset_path` binds an existing MovieGraphConfig. The latter runs through
the same executor; graph node authoring and graph variable overrides are not
part of the settings operation below.

## Configure output and quality

`movie_render_settings_get()` lists the loaded primary setting classes.
Use `setting_class` to read a class's defaults and native property schema, or
`job_id` to inspect the job's actual configuration. Extra plugin settings appear
when their modules are loaded. Enable their engine plugins before starting UE.

`movie_render_settings_set` patches a traditional job's settings in one
transaction. Each row contains a native `class_path`, optional `properties`,
`enabled` and `remove`. Properties use exact UE names and Unreal property text.
An invalid row rejects the group before changing the job.

```json
{
  "job_id": "MoviePipelineExecutorJob_0",
  "settings": [
    {
      "class_path": "/Script/MovieRenderPipelineCore.MoviePipelineOutputSetting",
      "properties": {
        "OutputDirectory": "(Path=\"D:/Renders/Shot01\")",
        "OutputResolution": "(X=1920,Y=1080)",
        "FileNameFormat": "{sequence_name}.{frame_number}",
        "bUseCustomFrameRate": "True",
        "OutputFrameRate": "(Numerator=24,Denominator=1)",
        "bUseCustomPlaybackRange": "True",
        "CustomStartFrame": "0",
        "CustomEndFrame": "120"
      }
    },
    {
      "class_path": "/Script/MovieRenderPipelineRenderPasses.MoviePipelineImageSequenceOutput_EXR"
    },
    {
      "class_path": "/Script/MovieRenderPipelineCore.MoviePipelineAntiAliasingSetting",
      "properties": {
        "SpatialSampleCount": "1",
        "TemporalSampleCount": "8",
        "EngineWarmUpCount": "32",
        "RenderWarmUpCount": "32"
      }
    }
  ]
}
```

Render passes, PNG/EXR, high-resolution tiles, console variables, color output,
game overrides and other primary settings use this same class/property schema.
Adding EXR keeps previously enabled outputs; disable or remove PNG explicitly
when only EXR is desired. A job needs both a render pass and a file output.
Sampling, motion blur, warm-up and quality remain native MRQ settings; select
them for the actual sequence and render mode.

## Render and collect results

`movie_render_start(dry_run=true)` checks the enabled queue. Call again with
`dry_run=false` to start the local PIE executor and receive `render_id` plus a
durable `receipt_path`. The call returns immediately. Continue with
`movie_render_status(render_id=...)` until `done=true`:

- `queued`, `starting`, `rendering`, `finalizing`: work is in progress.
- `completed` with `success=true`: the executor and native file outputs finished.
- `failed`: inspect `error_code`, `errors`, per-job output and the editor log.
- `cancelled`: an explicit cancellation finished.
- `interrupted`: the saved receipt has no live owner in this editor process.

`progress` is job-weighted progress from MRQ. It is not a time estimate.
`outputs` contains native job results and file paths, render pass, shot, size and
existence at completion. `log_messages` includes warnings/errors observed during
the render, with an explicit truncation flag, alongside executor `errors`.
Receipts live in `Saved/Nexus/RenderQueue/` and remain
queryable after restarting the project.

Use `movie_render_cancel(render_id=...)` to request cancellation and keep polling
until terminal. The renderer holds the editor's work scope until it stops; queue
inspection, progress and cancellation remain callable while rendering. Other
edits wait for completion. This executor renders locally in PIE; distributed or
new-process render farm executors are outside this interface.

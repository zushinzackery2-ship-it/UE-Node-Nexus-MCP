# Capture and isolated validation

Internal viewport screenshots read rendered pixels and do not require an always-on-top window.
Use `viewport_capture`; avoid helper scripts that call `SetForegroundWindow` or set `HWND_TOPMOST` unless the user requests window activation.
Its `filename` is a name without directory or extension (1–100 letters, digits, `_` or `-`); the editor appends `_<capture_id>.png` and returns `file_path` and `capture_id`. Invalid input fails with `invalid_request` and `error.details.field`.
Handle background refresh or minimized-viewport issues through capture scheduling and explicit diagnostics, rather than forcing the editor in front of the user's work.
Capture waits up to 10 seconds by default. If the receipt is still queued or rendering, follow `next` to `viewport_capture_status`. Completion requires the matching receipt and verified PNG.
Choose `target="pie"` for the game's image across asset editor focus changes.
Check `producer_view.world`, `viewport_type` and its `engine_frame` against the
receipt's frame. The producer is captured when the target submits the screenshot.
Publication defaults to isolation="off". Select isolation="auto" for classified Niagara, material rendering and function-interface changes, or "always" for all candidates. Inspect the result row's `safety_validation`: exact candidate/dependency binding, `baseline=live_memory`, engine/plugins/configuration, actual RHI, compile/save/exported readback and worker exit code 0. Dirty flags and original disk bytes survive baseline serialization. Explicit `safety_validate` uses `baseline=saved_disk`; transcode operations execute complete worker-owned publication. Legacy high-risk push requires checkout. Normal material values use the publishing transaction directly. Resource admission stays enabled; after explicit user authorization, `safety_allow_low_memory=true` on one push/continue or `allow_low_memory=true` on explicit validation permits that invocation's private workers to start below the memory threshold.
Inspect validation receipt `copied_bytes` and `timings` for project-specific copy/startup/execution/exit cost. Niagara storage failures include the parameter name, type and category/range reason; preserve those details when reporting failed export or publication.
Commit and push a related asset batch together: its high-risk candidates share one
copy and worker, with individual bound receipts and a shared `validation_id`.
`UE_NEXUS_VALIDATION_DIR` selects the output volume. Confirmed ended copies move to
`.del` for manual deletion while receipts and runtime logs stay available.

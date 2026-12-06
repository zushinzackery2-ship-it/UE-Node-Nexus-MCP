## Diagnose from evidence

An empty list alone does not establish whether the project has assets. Check
`project_context_get`, then `asset_list(package_paths=["/Game"], format="compact")`,
`auto_index_status` and bridge diagnostics as relevant to the failure.

For `unknown_field` / `unknown_query_field`, use the returned accepted fields and
mapping hints. `graph_snapshot_get` uses `graph_name` / `node_class_filter`;
`graph_node_search` uses `filters.node_class`. For `stale_target`, inspect the
reported target/dependency and measured revisions. For
`operation_outcome_unknown`, inspect state or the apply receipt before retrying.

Live material compilation submits missing shader work, then reports shader
readiness and the target RHI update fence. Diagnostics reads inspect loaded
objects. A compile result does not assert whole-frame GPU completion.

Read `ue_read(target="diagnostics", format="detail")` for PIE/MessageLog, script,
RHI and loaded Blueprint/AnimBlueprint/material diagnostics. Default reads retain
the latest PIE after it ends; `session_id` selects retained history and `cursor`
pages updated aggregates. Total counts survive cursor reads; returned counts
describe this page. Inspect coverage, unloaded/unsupported assets, `cursor_gap`,
`dropped_count` and `asset_counts_complete` before accepting a filtered zero.
Historical `related_log_items` stay separate; `include_history=false` skips them.
Every online result retains scoped `operation_diagnostics` and
`runtime_diagnostics`, including auto/artifact reads, failed operations, sync and
task/job polling. Runtime samples prioritize severe errors; cumulative session
counts remain visible on empty cursor pages. Asset totals use
`matched_error_count`. Stored evidence reports `live_state=false`; offline actions
report `runtime_observed=false`. Publication's runtime verification is `not_run`.
For project test acceptance, capture the active PIE session and editor instance,
end PIE and call `runtime_verification_get(session_id=..., instance_id=...,
functional_passed=...)`. Errors fail; identity/coverage/loss gaps are inconclusive.
Inspect `sources_complete` as well as asset coverage before accepting zero.
UE Python callbacks can capture and verify directly through
`unreal.NexusRuntimeDiagnosticsLibrary.runtime_diagnostics_json("")` and
`runtime_verification_json(session_id, instance_id, functional_passed)`.
Bound `log_tail_get` reads the exact instance log offline. EXITED status returns
`exit_evidence` and `last_editor_snapshot` with `stale=true`, `live_state=false`.
Use `safety_validate` operations `level_open` and `runtime_smoke_start` to validate
actual PIE/DX12 or DX11, structured runtime events, a verified PNG and exit code 0.
Smoke requires the copied worker; its durable receipt is read by `runtime_smoke_status`.
Transport consumes compatible requests within a frame time budget before world ticking.
Exclusive operations retain their frame boundary; map loading or TaskGraph pumping
cannot interleave another queued mutation.
Bridge save operations report read-only files directly. A start nobody can see
(managed, hidden or offscreen) has UE's OK-only "Low Drive Space" advisory
confirmed by the Guard and reported in `dialog_notices` with the locations and
free space. Any other startup prompt waits for its user as `waiting_for_user`;
requests meanwhile return `waiting_for_user` with the dialog in `details`.

# Concurrency and batching

For concurrent edits to the same asset, give each agent an independent
`ue_sync("checkout")` workspace in the same project repository. Local commits
retain their fork history; push merges them with current UE memory and returns
persistent conflicts when necessary. Load `workflow_guide_get(category="collaboration")`
for stage/commit, conflict resolution, history and recovery. The operation
rules below apply to direct bridge calls.

The bridge queues transport requests and executes at most one per editor frame
on `OnBeginFrame`, before world ticking. Pumping game-thread tasks during a world
tick, GC, shader wait or modal dialog cannot start another queued mutation.
The four pipe workers bound the queue at four requests; shutdown settles pending
responses before stopping transport. Parallel calls serialize at this frame
boundary, and save/GC/streaming/asynchronous ownership checks still apply.
All MCP workspaces for the same physical `.uproject` acquire the same editor
through `bridge_instance_ensure`. Independent checkouts need no extra editor.
Load the `instances` guide for lifecycle operations and ownership.

## Operation classes

- **Parallel-safe (read-only)**: all `kind="read"` operations
  (`asset_get`, `graph_snapshot_get`, `auto_index_query`,
  `blueprint_details_get`, `niagara_*_get`, `diagnostics_get`, ...). Issuing
  several concurrently is safe; they serialize on the game thread but cannot
  conflict.
- **Per-asset safe (writes)**: write operations on *different* assets do not
  conflict (`node_params_set` on two different materials, `asset_move` of two
  unrelated assets). Never target the same asset from two in-flight writes —
  order is not guaranteed once queued.
- **Sequential only**: operations that change what other calls resolve against:
  `bridge_instance_select` (rebinds the session), `level_open` (invalidates
  every previously read actor path), `asset_delete` / `asset_move` /
  `asset_rename` for paths other calls are about to use, `level_actor_delete`,
  `auto_index_rebuild`, and the hidden editor-lifecycle ops. Run these alone
  and re-read state afterwards.

## Practical rules

1. Front-load reads; they are cheap and safe to overlap.
2. One writer per asset. Batch a multi-step edit on one asset into a single
   `graph_patch_apply` / `graph_build_apply` call instead of many small writes.
3. After a rename/move/delete, re-resolve paths (AutoIndex short names via
   `ue_read(target="auto")`) before further writes.
4. Long-running requests (big compiles, whole-graph reads) hold the game thread;
   raise `UE_NEXUS_TIMEOUT_SECONDS` rather than firing the call repeatedly.

## batch_execute

`batch_execute` runs up to 100 internal operations sequentially in one call.
Reference an earlier result with `$steps[0].data.actor_path`. Use
`${$steps[0].data.actor_path}.Component` to make the interpolation boundary explicit.

- Every item is validated first (unknown operation, disabled group, missing
  required fields); an invalid batch executes nothing.
- Items run in order; by default the batch stops at the first failure and marks
  the rest as skipped (`continue_on_error=true` keeps going). A bridge
  connection failure always aborts the remainder.
- Each item reports `ok`, a compact summary, and diagnostic counts. Nesting
  `batch_execute` inside itself is rejected.

Use it for short, ordered sequences on the same workflow (create → wire →
compile). Prefer `ue_plan_validate` first for high-risk batches, and prefer a
single patch/build op over a batch when one exists.

## Background task queue

Viewport captures wait up to 10 seconds by default for a verified PNG. With
`wait_seconds=0`, the queued receipt returns immediately. Guard retains the
request and work scope through deferred drawing,
pixel verification and the terminal receipt. Bridge asset work, save watchers
and editor shutdown wait for that ownership to finish. Capability discovery
remains available while a capture owns resources.

Poll `viewport_capture_status` with `file_path` and `capture_id`. Only
`state=completed`, `done=true`, `ok=true` proves this request produced a complete
PNG with matching dimensions, size and digest. An existing file without a
receipt is `untracked`; it cannot complete a new request. Failed, timed-out,
replaced or interrupted requests report a terminal error. External UE screenshot
requests are refused before capture submission and are never cleared by Nexus.

For a long-running call you do not want to block on (a big `asset_compile`,
a heavy `graph_build_apply`, a whole `batch_execute`), submit it instead:

- `task_submit {"operation": ..., "payload": ...}` validates upfront exactly
  like a batch item, queues the call, and returns a `task_id` immediately.
- One background worker runs tasks strictly in submission order, so queued
  writes never interleave with each other over the bridge.
- Poll `task_status {"task_id": ...}` (or with no id to list all tasks), then
  fetch the stored full response with `task_result`. `task_cancel` only works
  while a task is still queued.
- Project-bound tasks persist their receipt and task ID across server restarts.
  An interrupted receipt lists confirmed saves and the first unconfirmed step.
  When a step's outcome is unknown, inspect the current map and saved packages
  before deciding whether to replay it.
- Submission reserves the exact project and instance before queueing. A later
  selection change cannot redirect an accepted task. Batch and publication
  scopes cover the whole operation; release stays pending until work finishes.
- Lifecycle operations cannot be submitted or batched. `level_open` and
  `editor_save_all` require exclusive admission; stale context epochs require
  a fresh `project_context_get` before reusing scene references.
- The wrapped call still honors `UE_NEXUS_TIMEOUT_SECONDS`; raise it for big
  compiles — the queue does not remove the per-call timeout.

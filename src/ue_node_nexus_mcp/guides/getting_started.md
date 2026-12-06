# Getting started with the thin facade

The MCP surface is exactly seven tools. Everything else is an internal operation
you discover, inspect, and run through them.

## The core loop

Configure `--project` or `UE_NEXUS_PROJECT_PATH` with the exact `.uproject`.
Use `bridge_instance_ensure` to reuse it (`reuse_only` by default); explicitly
choose `mode="reuse_or_start"` when startup is intended.
The call is held while the editor starts and returns a `startup` report: `ready`,
`waiting_for_user` with the prompt to show the user, or `starting` with the call
to repeat. Read the `instances` workflow guide for startup prompts, ownership,
cleanup, shared repositories and migration.

1. `ue_context_get()` — enabled groups, bound editor instance, facade tools.
2. `ue_capability_get(group="graph", detail="index")` — list operations in a group.
3. `ue_capability_get(operation="node_params_set", detail="schema")` — exact payload schema. Never guess parameters from an operation name.
4. `ue_execute(operation="node_params_set", payload={...})` — run it.
5. `ue_diff_get(since_token="diff_...")` — verify what changed.

`detail="examples"` returns a complete example payload for any operation.
Finish editor work with `bridge_instance_release`. Idle heartbeats and status
queries do not keep an unused editor alive.

## Everyday paths

- Read common live state with `ue_read(target="level")` or `ue_read(target="auto", asset_path=...)`.
- Publish a workspace change with `ue_sync("apply", paths=[...])`. Run checkout once to get editable files.
- Chain up to 100 calls with `batch_execute`. A later payload can use `$steps[0].data.actor_path`.
- Capture a level viewport with `viewport_capture`. The default wait is 10 seconds.
- Read or write an edit-layer height region with `landscape_height_region_get` or `landscape_height_region_set`.
- Copy a saved map with `level_snapshot_export`. The receipt lists dependency hashes and unsaved packages.

`ue_read` and common `ue_execute` reads return business data inline up to 48 KiB.
Use `format="detail"` when you need a broader source projection. For other
`ue_execute` reads, request `response={"mode": "full"}`.

Responses larger than the inline limit come back as an artifact handle instead
of raw data; fetch with `ue_read(target="artifact", query={"artifact_id": "..."})`.
Pages default to 48 KiB; add `path` (e.g. `"data.conflicts"`) to page a list by
whole items, and follow `next_read` / `page_lists_with`. A path through keys that
contain dots, such as asset paths, is a list of keys: `["conflicts", "/Game/M.M"]`;
the calls a page names already use that form.

## Write and verify

Routine camera, actor, material, and workspace edits execute by default.
Use `dry_run=True` to preview. Deletion, shutdown, and map replacement keep
their explicit guards. Verify results with the narrowest matching read.

## When something looks missing

If an operation named in the docs is absent from `ue_capability_get`, either its
feature group is disabled (check `ue_context_get`), it is flagged `hidden`
(retry with `include_hidden=true`), or the server process is running stale code.
